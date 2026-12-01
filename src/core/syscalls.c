#include "syscalls.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int str_casecmp(const char *a, const char *b) {
    if (!a || !b) return -1;
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static bool parse_bool_flag(const char *val) {
    return str_casecmp(val, "on") == 0 ||
           str_casecmp(val, "true") == 0 ||
           strcmp(val, "1") == 0 ||
           str_casecmp(val, "enabled") == 0;
}

static bool parse_strict_int(const char *s, int *out) {
    if (!s || s[0] == '\0') return false;
    char *end = NULL;
    long val = strtol(s, &end, 10);
    if (*end != '\0') return false;
    *out = (int)val;
    return true;
}

SimConfig sys_default_config(void) {
    SimConfig cfg = {
        .frames = DEFAULT_FRAME_COUNT,
        .page_size = DEFAULT_PAGE_SIZE,
        .mode = MODE_PAGING,
        .tlb = true,
        .tlb_size = DEFAULT_TLB_SIZE,
        .tlb_policy = POLICY_LRU,
        .tlb_time = DEFAULT_TLB_ACCESS_TIME,
        .mem_time = DEFAULT_MEMORY_ACCESS_TIME,
        .replace = POLICY_LRU,
        .nx = true,
        .color = true,
        .json = false,
        .quiet = false
    };
    return cfg;
}

void sys_session_init(SimSession *sess, const SimConfig *initial_cfg) {
    if (!sess) return;
    memset(sess, 0, sizeof(*sess));
    sess->config = initial_cfg ? *initial_cfg : sys_default_config();
    if (sess->config.frames < MIN_FRAMES || sess->config.frames > MAX_FRAMES) {
        sess->config.frames = DEFAULT_FRAME_COUNT;
    }
    if (!is_valid_page_size(sess->config.page_size)) {
        sess->config.page_size = DEFAULT_PAGE_SIZE;
    }
    if (sess->config.tlb_size < MIN_TLB_SIZE || sess->config.tlb_size > MAX_TLB_SIZE) {
        sess->config.tlb_size = DEFAULT_TLB_SIZE;
    }
    if (sess->config.tlb_time <= 0) sess->config.tlb_time = DEFAULT_TLB_ACCESS_TIME;
    if (sess->config.mem_time <= 0) sess->config.mem_time = DEFAULT_MEMORY_ACCESS_TIME;

    sys_init_hardware(sess);
}

void sys_session_destroy(SimSession *sess) {
    if (!sess) return;
    if (sess->hardware_initialized) {
        pm_destroy(&sess->pm);
        sess->hardware_initialized = false;
    }
}

void sys_init_hardware(SimSession *sess) {
    if (!sess) return;
    if (sess->hardware_initialized) {
        pm_destroy(&sess->pm);
    }
    pm_init(&sess->pm, sess->config.frames, sess->config.page_size, DEFAULT_KERNEL_FRAMES);
    sess->hardware_initialized = true;
    tlb_init(&sess->tlb, sess->config.tlb_size, sess->config.tlb_policy,
             sess->config.tlb_time, sess->config.mem_time, sess->config.tlb);
    mmu_init(&sess->mmu, sess->config.page_size, sess->config.nx, &sess->tlb);
    fh_init(&sess->fh);
    frm_init(&sess->frm, sess->config.replace);

    sess->process_count = 0;

    /* Create OS Kernel (PID 0) with reserved frames 0 and 1 */
    Process *kernel = &sess->processes[sess->process_count++];
    proc_init(kernel, 0, "Kernel", true, sess->config.page_size, 4);

    for (int f = 0; f < 2 && f < sess->pm.frame_count; f++) {
        PageTableEntry kpte = pte_default();
        kpte.frame = f;
        kpte.valid = true;
        kpte.present = true;
        kpte.read = true;
        kpte.write = true;
        kpte.execute = true;
        kpte.user = false;
        kpte.region = REGION_KERNEL;
        pt_set_entry(&kernel->page_table, f, &kpte);
    }

    sess->next_pid = 1;
}

void sys_init_demo_processes(SimSession *sess) {
    if (!sess || sess->process_count + 2 > MAX_PROCS) return;

    Process *proc1 = &sess->processes[sess->process_count++];
    proc_init(proc1, 1, "WebBrowser", false, sess->config.page_size, 16);
    proc_setup_standard_regions(proc1, &sess->pm);
    proc_setup_standard_segments(proc1);

    Process *proc2 = &sess->processes[sess->process_count++];
    proc_init(proc2, 2, "TextEditor", false, sess->config.page_size, 16);
    proc_setup_standard_regions(proc2, &sess->pm);
    proc_setup_standard_segments(proc2);

    for (int i = 0; i < sess->pm.frame_count; i++) {
        const PhysicalFrame *f = pm_get_frame_const(&sess->pm, i);
        if (f && !f->is_free && !f->is_kernel) {
            frm_record_allocation(&sess->frm, i);
        }
    }

    sess->next_pid = 3;
}

void sys_reset(SimSession *sess, char *out_msg, size_t msg_sz) {
    if (!sess) return;
    sys_init_hardware(sess);
    if (out_msg && msg_sz > 0) {
        snprintf(out_msg, msg_sz,
                 "System reset. Physical RAM reinitialized (%d frames x %dB).",
                 sess->config.frames, sess->config.page_size);
    }
}

Process *sys_find_process(SimSession *sess, int pid) {
    if (!sess) return NULL;
    for (int i = 0; i < sess->process_count; i++) {
        if (sess->processes[i].pid == pid) {
            return &sess->processes[i];
        }
    }
    return NULL;
}

const Process *sys_find_process_const(const SimSession *sess, int pid) {
    if (!sess) return NULL;
    for (int i = 0; i < sess->process_count; i++) {
        if (sess->processes[i].pid == pid) {
            return &sess->processes[i];
        }
    }
    return NULL;
}

bool sys_has_user_processes(const SimSession *sess) {
    if (!sess) return false;
    for (int i = 0; i < sess->process_count; i++) {
        if (sess->processes[i].pid > 0 && !proc_is_terminated(&sess->processes[i])) {
            return true;
        }
    }
    return false;
}

bool sys_config_set(SimSession *sess, const char *key, const char *value, char *out_msg, size_t msg_sz) {
    if (!sess || !key || !value) return false;

    if (str_casecmp(key, "frames") == 0 ||
        str_casecmp(key, "pagesize") == 0 ||
        str_casecmp(key, "mode") == 0) {
        if (sys_has_user_processes(sess)) {
            snprintf(out_msg, msg_sz,
                     "Cannot change '%s' while active user processes exist. Run 'reset' first.", key);
            return false;
        }
    }

    if (str_casecmp(key, "frames") == 0) {
        int n = 0;
        if (!parse_strict_int(value, &n) || n < MIN_FRAMES || n > MAX_FRAMES) {
            snprintf(out_msg, msg_sz, "Frames must be an integer between %d and %d", MIN_FRAMES, MAX_FRAMES);
            return false;
        }
        sess->config.frames = n;
        sys_init_hardware(sess);
        snprintf(out_msg, msg_sz, "Physical memory frames set to %d.", n);
        return true;
    }

    if (str_casecmp(key, "pagesize") == 0) {
        int n = 0;
        if (!parse_strict_int(value, &n) || !is_valid_page_size(n)) {
            snprintf(out_msg, msg_sz, "Page size must be 256, 1024, or 4096 bytes.");
            return false;
        }
        sess->config.page_size = n;
        sys_init_hardware(sess);
        snprintf(out_msg, msg_sz, "Page size set to %d bytes.", n);
        return true;
    }

    if (str_casecmp(key, "mode") == 0) {
        if (str_casecmp(value, "paging") == 0) {
            sess->config.mode = MODE_PAGING;
        } else if (str_casecmp(value, "segmentation") == 0) {
            sess->config.mode = MODE_SEGMENTATION;
        } else {
            snprintf(out_msg, msg_sz, "Mode must be 'paging' or 'segmentation'.");
            return false;
        }
        snprintf(out_msg, msg_sz, "Memory translation mode set to %s.", sim_mode_str(sess->config.mode));
        return true;
    }

    if (str_casecmp(key, "tlb") == 0) {
        bool enabled = parse_bool_flag(value);
        sess->config.tlb = enabled;
        sess->tlb.enabled = enabled;
        snprintf(out_msg, msg_sz, "TLB cache %s.", enabled ? "ENABLED" : "DISABLED");
        return true;
    }

    if (str_casecmp(key, "tlbsize") == 0) {
        int n = 0;
        if (!parse_strict_int(value, &n) || n < MIN_TLB_SIZE || n > MAX_TLB_SIZE) {
            snprintf(out_msg, msg_sz, "TLB size must be between %d and %d.", MIN_TLB_SIZE, MAX_TLB_SIZE);
            return false;
        }
        sess->config.tlb_size = n;
        sess->tlb.size = n;
        snprintf(out_msg, msg_sz, "TLB size set to %d entries.", n);
        return true;
    }

    if (str_casecmp(key, "tlbpolicy") == 0) {
        if (str_casecmp(value, "fifo") == 0) {
            sess->config.tlb_policy = POLICY_FIFO;
        } else if (str_casecmp(value, "lru") == 0) {
            sess->config.tlb_policy = POLICY_LRU;
        } else {
            snprintf(out_msg, msg_sz, "TLB policy must be 'fifo' or 'lru'.");
            return false;
        }
        sess->tlb.policy = sess->config.tlb_policy;
        snprintf(out_msg, msg_sz, "TLB replacement policy set to %s.", replace_policy_str(sess->config.tlb_policy));
        return true;
    }

    if (str_casecmp(key, "replace") == 0) {
        if (str_casecmp(value, "fifo") == 0) {
            sess->config.replace = POLICY_FIFO;
        } else if (str_casecmp(value, "lru") == 0) {
            sess->config.replace = POLICY_LRU;
        } else {
            snprintf(out_msg, msg_sz, "Page replacement policy must be 'fifo' or 'lru'.");
            return false;
        }
        sess->frm.policy = sess->config.replace;
        snprintf(out_msg, msg_sz, "Page replacement policy set to %s.", replace_policy_str(sess->config.replace));
        return true;
    }

    if (str_casecmp(key, "nx") == 0) {
        bool enabled = parse_bool_flag(value);
        sess->config.nx = enabled;
        sess->mmu.nx_enabled = enabled;
        snprintf(out_msg, msg_sz, "NX (No-Execute) protection %s.", enabled ? "ENFORCED" : "DISABLED");
        return true;
    }

    snprintf(out_msg, msg_sz, "Unknown configuration key '%s'. Type 'config' to view settings.", key);
    return false;
}

void sys_tlb_flush(SimSession *sess) {
    if (!sess) return;
    tlb_flush(&sess->tlb);
}

bool sys_create_process(SimSession *sess, const char *name, int page_count, int *out_pid, char *out_err, size_t err_sz) {
    if (!sess) return false;
    int pages = page_count < 1 ? 4 : page_count;
    if (pages > MAX_CREATE_PAGES) pages = MAX_CREATE_PAGES;

    if (sess->process_count >= MAX_PROCS) {
        if (out_err) snprintf(out_err, err_sz, "Process table limit (%d) reached.", MAX_PROCS);
        return false;
    }

    int pid = sess->next_pid++;
    Process *proc = &sess->processes[sess->process_count];
    proc_init(proc, pid, name, false, sess->config.page_size, pages + 2);

    /* Page 0: Unmapped NULL pointer trap */
    PageTableEntry null_pte = pte_default();
    null_pte.frame = -1;
    null_pte.valid = false;
    null_pte.present = false;
    null_pte.read = false;
    null_pte.write = false;
    null_pte.execute = false;
    null_pte.user = true;
    null_pte.region = REGION_NULL_TRAP;
    pt_set_entry(&proc->page_table, 0, &null_pte);

    static const RegionType cycle_regions[4] = {
        REGION_CODE, REGION_DATA, REGION_HEAP, REGION_STACK
    };

    for (int i = 1; i <= pages; i++) {
        RegionType rtype = cycle_regions[(i - 1) % 4];
        Permissions perms = default_region_permissions(rtype);
        char label[MAX_DATA_LEN];
        snprintf(label, sizeof(label), "%s [%s]", proc->name, region_type_str(rtype));

        int frame = pm_allocate_frame(&sess->pm, pid, i, false, label);
        if (frame == -1) {
            proc_terminate(proc, &sess->pm, NULL, 0);
            if (out_err) {
                snprintf(out_err, err_sz,
                         "Out of physical memory: Unable to allocate frame for page %d.", i);
            }
            return false;
        }

        PageTableEntry pte = pte_default();
        pte.frame = frame;
        pte.valid = true;
        pte.present = true;
        pte.read = perms.read;
        pte.write = perms.write;
        pte.execute = perms.execute;
        pte.user = true;
        pte.region = rtype;
        pt_set_entry(&proc->page_table, i, &pte);

        frm_record_allocation(&sess->frm, frame);
    }

    proc_setup_standard_segments(proc);
    sess->process_count++;
    if (out_pid) *out_pid = pid;
    return true;
}

bool sys_kill(
    SimSession *sess,
    int pid,
    int *out_freed,
    int max_freed,
    int *out_freed_count,
    char *out_name,
    size_t name_sz,
    char *out_err,
    size_t err_sz
) {
    if (!sess) return false;
    Process *proc = sys_find_process(sess, pid);
    if (!proc) {
        if (out_err) snprintf(out_err, err_sz, "Process %d not found.", pid);
        return false;
    }
    if (proc->is_kernel) {
        if (out_err) snprintf(out_err, err_sz, "Cannot kill OS Kernel (PID 0).");
        return false;
    }
    if (proc_is_terminated(proc)) {
        if (out_err) snprintf(out_err, err_sz, "Process %d is already terminated.", pid);
        return false;
    }

    int freed_buf[MAX_FRAMES];
    int freed_cnt = proc_terminate(proc, &sess->pm, freed_buf, MAX_FRAMES);
    tlb_flush_process(&sess->tlb, pid);

    if (out_freed && max_freed > 0) {
        int copy_n = freed_cnt < max_freed ? freed_cnt : max_freed;
        for (int i = 0; i < copy_n; i++) out_freed[i] = freed_buf[i];
    }
    if (out_freed_count) *out_freed_count = freed_cnt;
    if (out_name) snprintf(out_name, name_sz, "%s", proc->name);

    TranslationResult synthetic;
    memset(&synthetic, 0, sizeof(synthetic));
    synthetic.success = false;
    synthetic.pid = pid;
    synthetic.virtual_address = 0;
    synthetic.physical_address = -1;
    synthetic.fault.type = FAULT_MANUAL_TERMINATION;
    synthetic.fault.pid = pid;

    char list_buf[128] = {0};
    size_t pos = 0;
    for (int i = 0; i < freed_cnt && pos + 8 < sizeof(list_buf); i++) {
        int w = snprintf(list_buf + pos, sizeof(list_buf) - pos, "%s%d", i > 0 ? ", " : "", freed_buf[i]);
        if (w > 0) pos += (size_t)w;
    }
    snprintf(synthetic.fault.message, sizeof(synthetic.fault.message),
             "User killed process %d. Freed frames: [%s]", pid, list_buf);

    fh_handle_access_result(&sess->fh, &synthetic, proc, &sess->pm, "TERMINATE", NULL);
    return true;
}

bool sys_fork(
    SimSession *sess,
    int parent_pid,
    int *out_child_pid,
    char *out_child_name,
    size_t name_sz,
    char *out_err,
    size_t err_sz
) {
    if (!sess) return false;
    Process *parent = sys_find_process(sess, parent_pid);
    if (!parent) {
        if (out_err) snprintf(out_err, err_sz, "Process %d not found.", parent_pid);
        return false;
    }
    if (parent->is_kernel) {
        if (out_err) snprintf(out_err, err_sz, "Cannot fork Kernel process.");
        return false;
    }
    if (proc_is_terminated(parent)) {
        if (out_err) snprintf(out_err, err_sz, "Cannot fork terminated process %d.", parent_pid);
        return false;
    }
    if (sess->process_count >= MAX_PROCS) {
        if (out_err) snprintf(out_err, err_sz, "Process table limit (%d) reached.", MAX_PROCS);
        return false;
    }

    int child_pid = sess->next_pid++;
    Process *child = &sess->processes[sess->process_count++];
    proc_clone_cow(parent, child_pid, NULL, &sess->pm, child);

    if (out_child_pid) *out_child_pid = child_pid;
    if (out_child_name) snprintf(out_child_name, name_sz, "%s", child->name);
    return true;
}

bool sys_mprotect(SimSession *sess, int pid, int vpn, const Permissions *perms, char *out_msg, size_t msg_sz) {
    if (!sess || !perms) return false;
    Process *proc = sys_find_process(sess, pid);
    if (!proc) {
        snprintf(out_msg, msg_sz, "Process %d not found.", pid);
        return false;
    }
    if (proc_is_terminated(proc)) {
        snprintf(out_msg, msg_sz, "Process %d is terminated.", pid);
        return false;
    }
    PageTableEntry *pte = pt_get_entry(&proc->page_table, vpn);
    if (!pte) {
        snprintf(out_msg, msg_sz, "Page %d is not mapped in Process %d's page table.", vpn, pid);
        return false;
    }

    pte->read = perms->read;
    pte->write = perms->write;
    pte->execute = perms->execute;
    tlb_flush_process(&sess->tlb, pid);

    snprintf(out_msg, msg_sz, "Permissions for PID %d Page %d updated to '%c%c%c'.",
             pid, vpn,
             perms->read ? 'r' : '-',
             perms->write ? 'w' : '-',
             perms->execute ? 'x' : '-');
    return true;
}

bool sys_shm_map(
    SimSession *sess,
    int pid_a,
    int page_a,
    int pid_b,
    int page_b,
    const Permissions *perms_b,
    char *out_msg,
    size_t msg_sz
) {
    if (!sess || !perms_b) return false;
    Process *proc_a = sys_find_process(sess, pid_a);
    Process *proc_b = sys_find_process(sess, pid_b);

    if (!proc_a || proc_is_terminated(proc_a)) {
        snprintf(out_msg, msg_sz, "Process A (%d) not active.", pid_a);
        return false;
    }
    if (!proc_b || proc_is_terminated(proc_b)) {
        snprintf(out_msg, msg_sz, "Process B (%d) not active.", pid_b);
        return false;
    }

    PageTableEntry *pte_a = pt_get_entry(&proc_a->page_table, page_a);
    if (!pte_a || !pte_a->valid || pte_a->frame < 0) {
        snprintf(out_msg, msg_sz, "Process A does not own a valid physical frame at page %d.", page_a);
        return false;
    }

    int frame_num = pte_a->frame;
    pm_share_frame(&sess->pm, frame_num, pid_b);

    PageTableEntry pte_b = pte_default();
    pte_b.frame = frame_num;
    pte_b.valid = true;
    pte_b.present = true;
    pte_b.read = perms_b->read;
    pte_b.write = perms_b->write;
    pte_b.execute = perms_b->execute;
    pte_b.user = true;
    pte_b.is_shared = true;
    pte_b.region = REGION_SHARED_IPC;
    pt_set_entry(&proc_b->page_table, page_b, &pte_b);

    snprintf(out_msg, msg_sz,
             "Mapped Frame %d (from PID %d Page %d) into PID %d Page %d with permissions '%c%c%c'.",
             frame_num, pid_a, page_a, pid_b, page_b,
             perms_b->read ? 'r' : '-',
             perms_b->write ? 'w' : '-',
             perms_b->execute ? 'x' : '-');
    return true;
}

static bool sys_page_fault_handler(Process *proc, int vpn, PageTableEntry *pte, void *user_ctx) {
    SimSession *sess = (SimSession *)user_ctx;
    if (!sess || !proc || !pte) return false;

    int frame_num = pm_allocate_frame(&sess->pm, proc->pid, vpn, proc->is_kernel, NULL);
    if (frame_num != -1) {
        pte->frame = frame_num;
        pte->present = true;
        frm_record_allocation(&sess->frm, frame_num);
        return true;
    }

    int victim = frm_choose_victim_frame(&sess->frm, &sess->pm);
    if (victim == -1) return false;

    PhysicalFrame *old_f = pm_get_frame(&sess->pm, victim);
    if (!old_f) return false;

    Process *victim_proc = sys_find_process(sess, old_f->pid);
    if (victim_proc) {
        PageTableEntry *v_pte = pt_get_entry(&victim_proc->page_table, old_f->vpn);
        if (v_pte) {
            v_pte->present = false;
            v_pte->frame = -1;
        }
    }

    old_f->pid = proc->pid;
    old_f->vpn = vpn;
    old_f->is_free = false;
    old_f->is_kernel = false;
    old_f->ref_count = 1;
    old_f->shared_pid_count = 1;
    old_f->shared_pids[0] = proc->pid;
    if (old_f->bytes && old_f->alloc_size > 0) {
        memset(old_f->bytes, 0, old_f->alloc_size);
    }
    snprintf(old_f->data, sizeof(old_f->data), "%s [Swapped In Page %d]", proc->name, vpn);

    pte->frame = victim;
    pte->present = true;
    frm_record_allocation(&sess->frm, victim);
    return true;
}

bool sys_access(
    SimSession *sess,
    int pid,
    long long virtual_address,
    AccessType access_type,
    TranslationResult *out_res,
    AccessLogEntry *out_log,
    char *out_err,
    size_t err_sz
) {
    if (!sess || !out_res) return false;
    Process *proc = sys_find_process(sess, pid);
    if (!proc) {
        if (out_err) snprintf(out_err, err_sz, "Process PID %d does not exist.", pid);
        return false;
    }

    if (sess->config.mode == MODE_PAGING) {
        mmu_translate_and_access(&sess->mmu, proc, virtual_address, access_type,
                                 &sess->pm, sys_page_fault_handler, sess, out_res);
        if (out_res->frame >= 0) {
            frm_record_access(&sess->frm, out_res->frame);
        }
    } else {
        const char *seg_name = "code";
        int offset = (int)virtual_address;
        if (virtual_address < 0x0800) {
            seg_name = "code";
            offset = (int)virtual_address;
        } else if (virtual_address < 0x1000) {
            seg_name = "data";
            offset = (int)(virtual_address - 0x0800);
        } else if (virtual_address < 0x1400) {
            seg_name = "heap";
            offset = (int)(virtual_address - 0x1000);
        } else {
            seg_name = "stack";
            offset = (int)(virtual_address - 0x1400);
        }
        seg_translate_and_access(proc, seg_name, offset, access_type, out_res);
        out_res->virtual_address = virtual_address;
    }

    fh_handle_access_result(&sess->fh, out_res, proc, &sess->pm, NULL, out_log);
    return true;
}

bool sys_export_log_csv(const SimSession *sess, const char *file_path, int *out_count, char *out_err, size_t err_sz) {
    if (!sess || !file_path) return false;
    FILE *fp = fopen(file_path, "w");
    if (!fp) {
        if (out_err) snprintf(out_err, err_sz, "Unable to open '%s' for writing.", file_path);
        return false;
    }

    fprintf(fp, "ID,Timestamp,PID,Process,AccessType,VirtualAddress,PhysicalAddress,Verdict,FaultType,Explanation\n");
    for (int i = 0; i < sess->fh.log_count; i++) {
        const AccessLogEntry *l = &sess->fh.logs[i];
        fprintf(fp, "%d,\"%s\",%d,\"%s\",%s,\"%s\",\"%s\",%s,\"%s\",\"",
                l->id, l->timestamp, l->pid, l->process_name, l->access_label,
                l->vaddr_hex, l->paddr_hex[0] ? l->paddr_hex : "N/A",
                l->success ? "ALLOWED" : "DENIED",
                l->fault_type != FAULT_NONE ? fault_type_str(l->fault_type) : "NONE");
        for (const char *p = l->explanation; *p; p++) {
            if (*p == '"') fputs("\"\"", fp);
            else fputc(*p, fp);
        }
        fprintf(fp, "\"\n");
    }

    fclose(fp);
    if (out_count) *out_count = sess->fh.log_count;
    return true;
}

bool sys_export_stats_json(const SimSession *sess, const char *file_path, char *out_err, size_t err_sz) {
    if (!sess || !file_path) return false;
    FILE *fp = fopen(file_path, "w");
    if (!fp) {
        if (out_err) snprintf(out_err, err_sz, "Unable to open '%s' for writing.", file_path);
        return false;
    }

    FaultStats f = fh_get_stats(&sess->fh);
    TLBStats t = tlb_get_stats(&sess->tlb);
    MemoryStats m = pm_get_stats(&sess->pm);

    time_t now = time(NULL);
    struct tm gm;
    char iso[32] = "1970-01-01T00:00:00Z";
    if (gmtime_r(&now, &gm) != NULL) {
        strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &gm);
    }

    fprintf(fp,
            "{\n"
            "  \"timestamp\": \"%s\",\n"
            "  \"config\": {\n"
            "    \"frames\": %d,\n"
            "    \"pageSize\": %d,\n"
            "    \"mode\": \"%s\",\n"
            "    \"tlb\": %s,\n"
            "    \"tlbSize\": %d,\n"
            "    \"tlbPolicy\": \"%s\",\n"
            "    \"replace\": \"%s\",\n"
            "    \"nx\": %s\n"
            "  },\n"
            "  \"faults\": {\n"
            "    \"totalAccesses\": %d,\n"
            "    \"successfulAccesses\": %d,\n"
            "    \"totalFaults\": %d,\n"
            "    \"terminatedProcesses\": %d,\n"
            "    \"faultCounts\": {\n"
            "      \"OUT_OF_BOUNDS\": %d,\n"
            "      \"INVALID_PAGE\": %d,\n"
            "      \"PAGE_FAULT\": %d,\n"
            "      \"PROTECTION_VIOLATION\": %d,\n"
            "      \"PRIVILEGE_VIOLATION\": %d,\n"
            "      \"SEGMENT_LIMIT\": %d\n"
            "    }\n"
            "  },\n"
            "  \"tlb\": {\n"
            "    \"size\": %d,\n"
            "    \"policy\": \"%s\",\n"
            "    \"enabled\": %s,\n"
            "    \"hits\": %d,\n"
            "    \"misses\": %d,\n"
            "    \"totalLookups\": %d,\n"
            "    \"hitRatio\": %.1f,\n"
            "    \"effectiveAccessTime\": %.2f\n"
            "  },\n"
            "  \"memory\": {\n"
            "    \"totalFrames\": %d,\n"
            "    \"freeFrames\": %d,\n"
            "    \"usedFrames\": %d,\n"
            "    \"kernelFrames\": %d,\n"
            "    \"userFrames\": %d,\n"
            "    \"utilizationPct\": %.1f\n"
            "  }\n"
            "}\n",
            iso,
            sess->config.frames, sess->config.page_size, sim_mode_str(sess->config.mode),
            sess->config.tlb ? "true" : "false", sess->config.tlb_size,
            replace_policy_str(sess->config.tlb_policy), replace_policy_str(sess->config.replace),
            sess->config.nx ? "true" : "false",
            f.total_accesses, f.successful_accesses, f.total_faults, f.terminated_processes,
            f.fault_counts[FAULT_OUT_OF_BOUNDS], f.fault_counts[FAULT_INVALID_PAGE],
            f.fault_counts[FAULT_PAGE_FAULT], f.fault_counts[FAULT_PROTECTION_VIOLATION],
            f.fault_counts[FAULT_PRIVILEGE_VIOLATION], f.fault_counts[FAULT_SEGMENT_LIMIT],
            t.size, replace_policy_str(t.policy), t.enabled ? "true" : "false",
            t.hits, t.misses, t.total_lookups, t.hit_ratio, t.effective_access_time,
            m.total_frames, m.free_frames, m.used_frames, m.kernel_frames, m.user_frames, m.utilization_pct);

    fclose(fp);
    return true;
}
