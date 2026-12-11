#include "mmu.h"
#include <stdio.h>
#include <string.h>

static TranslationStep *push_step(TranslationResult *res, int step_num, const char *name, StepResultKind kind) {
    if (!res || res->step_count >= MAX_STEPS) return NULL;
    TranslationStep *s = &res->steps[res->step_count++];
    memset(s, 0, sizeof(*s));
    s->step = step_num;
    s->frame = -1;
    s->new_frame = -1;
    s->old_frame = -1;
    s->physical_address = -1;
    s->result = kind;
    snprintf(s->name, sizeof(s->name), "%s", name);
    return s;
}

void mmu_init(MMU *mmu, int page_size, bool nx_enabled, TLB *tlb) {
    if (!mmu) return;
    mmu->page_size = is_valid_page_size(page_size) ? page_size : DEFAULT_PAGE_SIZE;
    mmu->nx_enabled = nx_enabled;
    mmu->tlb = tlb;
}

void mmu_translate_and_access(
    MMU *mmu,
    Process *proc,
    long long virtual_address,
    AccessType access_type,
    PhysicalMemory *pm,
    PageFaultHandlerFn pf_handler,
    void *pf_ctx,
    TranslationResult *out
) {
    if (!mmu || !out) return;
    memset(out, 0, sizeof(*out));
    out->pid = proc ? proc->pid : -1;
    out->virtual_address = virtual_address;
    out->physical_address = -1;
    out->vpn = -1;
    out->offset = -1;
    out->frame = -1;
    out->page_size = mmu->page_size;
    out->access_type = access_type;

    /* STEP 1: Address Splitting */
    SplitAddressResult split;
    if (!split_address(virtual_address, mmu->page_size, &split)) {
        TranslationStep *s = push_step(out, 1, "SPLIT_ADDRESS", STEP_FAIL);
        if (s) snprintf(s->description, sizeof(s->description), "Invalid virtual address: %lld", virtual_address);
        out->fault.type = FAULT_OUT_OF_BOUNDS;
        snprintf(out->fault.message, sizeof(out->fault.message), "Invalid virtual address: %lld", virtual_address);
        out->fault.pid = proc ? proc->pid : -1;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    out->vpn = split.vpn;
    out->offset = split.offset;

    {
        char vhex[32], vpnhex[32], offhex[32];
        format_hex(virtual_address, 4, vhex, sizeof(vhex));
        format_hex(split.vpn, 2, vpnhex, sizeof(vpnhex));
        format_hex(split.offset, 3, offhex, sizeof(offhex));
        TranslationStep *s = push_step(out, 1, "SPLIT_ADDRESS", STEP_PASS);
        if (s) {
            s->vpn = split.vpn;
            s->offset = split.offset;
            s->page_size = mmu->page_size;
            snprintf(s->description, sizeof(s->description),
                     "Split %s with Page Size %dB (%d offset bits) -> VPN: %d (%s), Offset: %d (%s)",
                     vhex, mmu->page_size, split.page_offset_bits, split.vpn, vpnhex, split.offset, offhex);
        }
    }

    /* Check if process is running */
    if (!proc || proc_is_terminated(proc)) {
        TranslationStep *s = push_step(out, 2, "PROCESS_STATUS", STEP_FAIL);
        if (s) snprintf(s->description, sizeof(s->description), "Process %d is not running.", proc ? proc->pid : -1);
        out->fault.type = FAULT_OUT_OF_BOUNDS;
        snprintf(out->fault.message, sizeof(out->fault.message), "Process is terminated or does not exist.");
        out->fault.pid = proc ? proc->pid : -1;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    /* STEP 2: Bounds Check */
    if (split.vpn >= proc->virtual_page_limit) {
        TranslationStep *s = push_step(out, 2, "BOUNDS_CHECK", STEP_FAIL);
        if (s) {
            s->vpn = split.vpn;
            s->limit = proc->virtual_page_limit;
            snprintf(s->description, sizeof(s->description),
                     "VPN %d exceeds process address space limit (%d pages). Access is out of bounds!",
                     split.vpn, proc->virtual_page_limit);
        }
        out->fault.type = FAULT_OUT_OF_BOUNDS;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Segmentation Fault: Virtual page %d exceeds virtual address limit %d.",
                 split.vpn, proc->virtual_page_limit);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_step(out, 2, "BOUNDS_CHECK", STEP_PASS);
        if (s) {
            s->vpn = split.vpn;
            s->limit = proc->virtual_page_limit;
            snprintf(s->description, sizeof(s->description),
                     "VPN %d is within process bounds (limit: %d pages).",
                     split.vpn, proc->virtual_page_limit);
        }
    }

    /* STEP 3: TLB Lookup */
    bool tlb_hit = false;
    if (mmu->tlb && mmu->tlb->enabled) {
        TLBEntry *tlb_entry = tlb_lookup(mmu->tlb, proc->pid, split.vpn);
        if (tlb_entry) {
            tlb_hit = true;
            out->tlb_hit = true;
            TranslationStep *s = push_step(out, 3, "TLB_LOOKUP", STEP_PASS);
            if (s) {
                s->vpn = split.vpn;
                s->frame = tlb_entry->frame;
                s->has_frame = true;
                snprintf(s->description, sizeof(s->description),
                         "TLB HIT! Found mapping for PID %d, VPN %d -> Frame %d. Skipping page table memory walk.",
                         proc->pid, split.vpn, tlb_entry->frame);
            }
        } else {
            TranslationStep *s = push_step(out, 3, "TLB_LOOKUP", STEP_INFO);
            if (s) {
                s->vpn = split.vpn;
                snprintf(s->description, sizeof(s->description),
                         "TLB MISS for PID %d, VPN %d. Hardware page table walk required.",
                         proc->pid, split.vpn);
            }
        }
    } else {
        TranslationStep *s = push_step(out, 3, "TLB_LOOKUP", STEP_INFO);
        if (s) {
            snprintf(s->description, sizeof(s->description),
                     "TLB is disabled or not configured. Proceeding to page table walk.");
        }
    }

    /* STEP 4: Page Table Walk & Valid Check */
    PageTableEntry *pte = pt_get_entry(&proc->page_table, split.vpn);
    if (!pte || !pte->valid) {
        TranslationStep *s = push_step(out, 4, "VALID_CHECK", STEP_FAIL);
        if (s) {
            s->vpn = split.vpn;
            snprintf(s->description, sizeof(s->description),
                     "PTE for VPN %d has valid = 0 (or unmapped). NULL pointer or invalid page access detected!",
                     split.vpn);
        }
        out->fault.type = FAULT_INVALID_PAGE;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Segmentation Fault: Invalid page reference at VPN %d (valid = 0).", split.vpn);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_step(out, 4, "VALID_CHECK", STEP_PASS);
        if (s) {
            s->vpn = split.vpn;
            s->frame = pte->frame;
            s->has_frame = (pte->frame >= 0);
            if (pte->frame >= 0) {
                snprintf(s->description, sizeof(s->description),
                         "Page table walk succeeded. PTE at VPN %d is VALID (valid = 1). Mapped to Frame %d.",
                         split.vpn, pte->frame);
            } else {
                snprintf(s->description, sizeof(s->description),
                         "Page table walk succeeded. PTE at VPN %d is VALID (valid = 1). Mapped to Frame None.",
                         split.vpn);
            }
        }
    }

    /* STEP 5: Present Bit Check */
    if (!pte->present) {
        if (pf_handler) {
            TranslationStep *s_info = push_step(out, 5, "PRESENT_CHECK", STEP_INFO);
            if (s_info) {
                s_info->vpn = split.vpn;
                snprintf(s_info->description, sizeof(s_info->description),
                         "PTE present bit is 0! Page not in RAM. Triggering OS Page Fault Handler...");
            }

            if (pf_handler(proc, split.vpn, pte, pf_ctx)) {
                TranslationStep *s_res = push_step(out, 5, "PAGE_FAULT_RESOLVE", STEP_PASS);
                if (s_res) {
                    s_res->vpn = split.vpn;
                    s_res->frame = pte->frame;
                    s_res->has_frame = true;
                    snprintf(s_res->description, sizeof(s_res->description),
                             "Page Fault successfully resolved by OS. Page loaded into Frame %d. Present bit set to 1.",
                             pte->frame);
                }
            } else {
                TranslationStep *s_fail = push_step(out, 5, "PRESENT_CHECK", STEP_FAIL);
                if (s_fail) {
                    s_fail->vpn = split.vpn;
                    snprintf(s_fail->description, sizeof(s_fail->description),
                             "Page Fault resolution failed (Out of memory / swap error).");
                }
                out->fault.type = FAULT_PAGE_FAULT;
                snprintf(out->fault.message, sizeof(out->fault.message),
                         "Page Fault: Page not present in physical RAM (valid=1, present=0).");
                out->fault.pid = proc->pid;
                out->fault.virtual_address = virtual_address;
                out->fault.access_type = access_type;
                return;
            }
        } else {
            TranslationStep *s = push_step(out, 5, "PRESENT_CHECK", STEP_FAIL);
            if (s) {
                s->vpn = split.vpn;
                snprintf(s->description, sizeof(s->description),
                         "PTE present bit is 0! Page is valid but not loaded in physical RAM. Raising PAGE_FAULT exception to OS.");
            }
            out->fault.type = FAULT_PAGE_FAULT;
            snprintf(out->fault.message, sizeof(out->fault.message),
                     "Page Fault: Page %d not present in physical RAM (valid=1, present=0).", split.vpn);
            out->fault.pid = proc->pid;
            out->fault.virtual_address = virtual_address;
            out->fault.access_type = access_type;
            return;
        }
    } else {
        TranslationStep *s = push_step(out, 5, "PRESENT_CHECK", STEP_PASS);
        if (s) {
            s->vpn = split.vpn;
            s->frame = pte->frame;
            s->has_frame = (pte->frame >= 0);
            snprintf(s->description, sizeof(s->description), "Page is PRESENT in physical RAM (present = 1).");
        }
    }

    /* STEP 6: Privilege Check */
    if (!pte->user && !proc->is_kernel) {
        TranslationStep *s = push_step(out, 6, "PRIVILEGE_CHECK", STEP_FAIL);
        if (s) {
            s->vpn = split.vpn;
            s->user_bit = pte->user;
            snprintf(s->description, sizeof(s->description),
                     "Access Denied! Page %d requires SUPERVISOR privilege (U=0/Kernel), but Process %d is running in USER mode.",
                     split.vpn, proc->pid);
        }
        out->fault.type = FAULT_PRIVILEGE_VIOLATION;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Privilege Violation: User-mode process %d attempted to access kernel-protected page %d.",
                 proc->pid, split.vpn);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_step(out, 6, "PRIVILEGE_CHECK", STEP_PASS);
        if (s) {
            s->user_bit = pte->user;
            snprintf(s->description, sizeof(s->description),
                     "Privilege check passed. Process privilege level satisfies page requirement (%s).",
                     pte->user ? "User accessible" : "Kernel mode");
        }
    }

    /* STEP 7: Permission Check (R / W / X) + COW + NX */
    bool perm_passed = false;
    char fail_reason[192] = {0};

    if (access_type == ACCESS_READ) {
        if (pte->read) {
            perm_passed = true;
        } else {
            snprintf(fail_reason, sizeof(fail_reason),
                     "Read permission bit is 0 (R=0). Cannot read from this page.");
        }
    } else if (access_type == ACCESS_WRITE) {
        if (pte->write) {
            perm_passed = true;
        } else if (pte->is_cow && pm) {
            TranslationStep *s_cow = push_step(out, 7, "COW_DETECTION", STEP_INFO);
            if (s_cow) {
                s_cow->vpn = split.vpn;
                s_cow->old_frame = pte->frame;
                snprintf(s_cow->description, sizeof(s_cow->description),
                         "Write to Copy-On-Write page detected (W=0, isCow=true). Triggering OS Copy-On-Write handler...");
            }

            PhysicalFrame *old_frame = pm_get_frame(pm, pte->frame);
            if (old_frame && old_frame->ref_count > 1) {
                char label[MAX_DATA_LEN];
                snprintf(label, sizeof(label), "%s [Private COW Page %d]", proc->name, split.vpn);
                int new_frame = pm_allocate_frame(pm, proc->pid, split.vpn, proc->is_kernel, label);

                if (new_frame != -1) {
                    int old_num = old_frame->frame_number;
                    pm_copy_frame_bytes(pm, new_frame, old_num);
                    pm_decrement_ref_or_free(pm, pte->frame, proc->pid);
                    pte->frame = new_frame;
                    pte->write = true;
                    pte->is_cow = false;
                    out->is_cow_resolved = true;
                    perm_passed = true;

                    TranslationStep *s_res = push_step(out, 7, "COW_RESOLVED", STEP_PASS);
                    if (s_res) {
                        s_res->new_frame = new_frame;
                        s_res->old_frame = old_num;
                        s_res->frame = new_frame;
                        snprintf(s_res->description, sizeof(s_res->description),
                                 "COW Completed: Allocated private Frame %d, decremented shared reference on Frame %d. Write permission granted.",
                                 new_frame, old_num);
                    }
                } else {
                    snprintf(fail_reason, sizeof(fail_reason),
                             "Out of memory: Unable to allocate private frame for Copy-On-Write.");
                }
            } else {
                pte->write = true;
                pte->is_cow = false;
                out->is_cow_resolved = true;
                perm_passed = true;

                TranslationStep *s_res = push_step(out, 7, "COW_RESOLVED", STEP_PASS);
                if (s_res) {
                    s_res->new_frame = pte->frame;
                    s_res->frame = pte->frame;
                    snprintf(s_res->description, sizeof(s_res->description),
                             "COW Completed: Process is sole owner of Frame %d. Elevated write permission directly without allocation.",
                             pte->frame);
                }
            }
        } else {
            snprintf(fail_reason, sizeof(fail_reason),
                     "Write permission denied! Page is Read-Only (W=0). Attempted modification of protected memory.");
        }
    } else if (access_type == ACCESS_EXECUTE) {
        if (pte->execute) {
            perm_passed = true;
        } else if (!mmu->nx_enabled) {
            perm_passed = true;
            TranslationStep *s_nx = push_step(out, 7, "NX_OVERRIDE", STEP_INFO);
            if (s_nx) {
                snprintf(s_nx->description, sizeof(s_nx->description),
                         "WARNING: NX (No-Execute) protection is DISABLED. Instruction fetch allowed from non-executable page (X=0).");
            }
        } else {
            snprintf(fail_reason, sizeof(fail_reason),
                     "Execution Denied! NX (No-Execute) protection blocked execution from non-executable page (X=0).");
        }
    }

    char perm_str[16];
    pte_get_permission_string(pte, perm_str, sizeof(perm_str));

    if (!perm_passed) {
        TranslationStep *s = push_step(out, 7, "PERMISSION_CHECK", STEP_FAIL);
        if (s) {
            snprintf(s->permissions, sizeof(s->permissions), "%s", perm_str);
            snprintf(s->description, sizeof(s->description),
                     "Protection Fault: %s [PTE: %s]", fail_reason, perm_str);
        }
        out->fault.type = FAULT_PROTECTION_VIOLATION;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Protection Violation: Denied %s access on page %d [Perms: %s].",
                 access_type_str(access_type), split.vpn, perm_str);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = virtual_address;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_step(out, 7, "PERMISSION_CHECK", STEP_PASS);
        if (s) {
            snprintf(s->permissions, sizeof(s->permissions), "%s", perm_str);
            snprintf(s->description, sizeof(s->description),
                     "Permission check passed. Instruction %s allowed [Perms: %s].",
                     access_type_str(access_type), perm_str);
        }
    }

    /* STEP 8: Compute Physical Address & Perform Backing Memory Access */
    int frame = pte->frame;
    long long physical_address = ((long long)frame * mmu->page_size) + split.offset;
    out->frame = frame;
    out->physical_address = physical_address;

    if (pm) {
        if (access_type == ACCESS_WRITE) {
            pm_write_byte(pm, frame, split.offset, 0xA5);
        } else {
            uint8_t byte_val = 0;
            pm_read_byte(pm, frame, split.offset, &byte_val);
            (void)byte_val;
        }
    }

    {
        char pa_hex[32];
        format_hex(physical_address, 4, pa_hex, sizeof(pa_hex));
        TranslationStep *s = push_step(out, 8, "COMPUTE_PHYSICAL_ADDRESS", STEP_PASS);
        if (s) {
            s->frame = frame;
            s->offset = split.offset;
            s->page_size = mmu->page_size;
            s->physical_address = physical_address;
            snprintf(s->description, sizeof(s->description),
                     "Physical Address = (Frame %d * %d) + Offset %d = %s (%lld)",
                     frame, mmu->page_size, split.offset, pa_hex, physical_address);
        }
    }

    /* STEP 9: Hardware Tracking Bits & TLB Fill */
    pte->referenced = true;
    if (access_type == ACCESS_WRITE) {
        pte->dirty = true;
    }
    if (mmu->tlb && mmu->tlb->enabled && !tlb_hit) {
        tlb_insert(mmu->tlb, proc->pid, split.vpn, frame, NULL, NULL);
    }

    {
        TranslationStep *s = push_step(out, 9, "UPDATE_TRACKING_BITS", STEP_INFO);
        if (s) {
            s->referenced = pte->referenced;
            s->dirty = pte->dirty;
            snprintf(s->description, sizeof(s->description),
                     "Updated hardware bits: Referenced = 1%s. Memory access complete!",
                     access_type == ACCESS_WRITE ? ", Dirty = 1" : "");
        }
    }

    out->success = true;
}
