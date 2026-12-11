#include "process.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void assign_default_color(int pid, char *buf, size_t buf_size) {
    if (pid == 0) {
        snprintf(buf, buf_size, "#475569");
        return;
    }
    static const char *palette[] = {
        "#2563eb", "#059669", "#d97706", "#7c3aed", "#db2777", "#0891b2", "#ea580c"
    };
    int idx = (pid > 0 ? pid - 1 : 0) % 7;
    snprintf(buf, buf_size, "%s", palette[idx]);
}

void proc_init(Process *proc, int pid, const char *name, bool is_kernel, int page_size, int virtual_page_limit) {
    if (!proc) return;
    memset(proc, 0, sizeof(*proc));
    proc->pid = pid;
    if (name && name[0] != '\0') {
        snprintf(proc->name, sizeof(proc->name), "%s", name);
    } else {
        snprintf(proc->name, sizeof(proc->name), "Process %d", pid);
    }
    proc->state = PROC_RUNNING;
    proc->is_kernel = (pid == 0) || is_kernel;
    pt_init(&proc->page_table, pid);
    proc->virtual_page_limit = virtual_page_limit > 0 ? virtual_page_limit : 16;
    proc->page_size = is_valid_page_size(page_size) ? page_size : DEFAULT_PAGE_SIZE;
    assign_default_color(pid, proc->color, sizeof(proc->color));
}

bool proc_allocate_region(Process *proc, RegionType region_type, int start_vpn, int page_count, const Permissions *perms_opt, PhysicalMemory *pm) {
    if (!proc || !pm || start_vpn < 0 || page_count <= 0 || start_vpn + page_count > MAX_VPNS) {
        return false;
    }

    Permissions perms = perms_opt ? *perms_opt : default_region_permissions(region_type);
    const char *rname = region_type_str(region_type);
    char upper_name[32];
    size_t k = 0;
    for (; rname[k] && k + 1 < sizeof(upper_name); k++) {
        upper_name[k] = (char)toupper((unsigned char)rname[k]);
    }
    upper_name[k] = '\0';

    int allocated_vpns[MAX_VPNS];
    int allocated_count = 0;

    for (int i = 0; i < page_count; i++) {
        int vpn = start_vpn + i;
        char label[MAX_DATA_LEN];
        snprintf(label, sizeof(label), "%s [%s P%d]", proc->name, upper_name, i);

        int frame = pm_allocate_frame(pm, proc->pid, vpn, proc->is_kernel, label);
        if (frame == -1) {
            for (int r = 0; r < allocated_count; r++) {
                int rvpn = allocated_vpns[r];
                PageTableEntry *e = pt_get_entry(&proc->page_table, rvpn);
                if (e && e->frame >= 0) {
                    pm_free_frame(pm, e->frame);
                }
                pt_remove_entry(&proc->page_table, rvpn);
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
        pte.user = perms_opt ? perms.user : !proc->is_kernel;
        pte.region = region_type;

        pt_set_entry(&proc->page_table, vpn, &pte);
        allocated_vpns[allocated_count++] = vpn;
    }

    if (proc->region_count < MAX_REGIONS) {
        RegionInfo *ri = &proc->regions[proc->region_count++];
        ri->type = region_type;
        snprintf(ri->name, sizeof(ri->name), "%s", rname);
        ri->start_vpn = start_vpn;
        ri->page_count = page_count;
        ri->perms = perms;
    }

    if (start_vpn + page_count > proc->virtual_page_limit) {
        proc->virtual_page_limit = start_vpn + page_count + 2;
    }

    return true;
}

void proc_setup_standard_regions(Process *proc, PhysicalMemory *pm) {
    if (!proc || !pm) return;
    if (proc->is_kernel) {
        Permissions kperms = default_region_permissions(REGION_KERNEL);
        proc_allocate_region(proc, REGION_KERNEL, 0, 2, &kperms, pm);
        return;
    }

    /* Page 0 intentionally unmapped (valid = false) to trap NULL dereferences */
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

    /* VPN 1: Code, VPN 2: Data, VPN 3: Heap, VPN 4: Guard Page (unmapped), VPN 5: Stack */
    proc_allocate_region(proc, REGION_CODE,  1, 1, NULL, pm);
    proc_allocate_region(proc, REGION_DATA,  2, 1, NULL, pm);
    proc_allocate_region(proc, REGION_HEAP,  3, 1, NULL, pm);
    proc_allocate_region(proc, REGION_STACK, 5, 1, NULL, pm);

    proc->virtual_page_limit = 8;
}

void proc_setup_standard_segments(Process *proc) {
    if (!proc) return;
    proc->segment_count = 4;

    proc->segments[0] = (SegmentDescriptor){ "code",  0x0000, 0x0800, true, false, true };
    proc->segments[1] = (SegmentDescriptor){ "data",  0x0800, 0x0800, true, true,  false };
    proc->segments[2] = (SegmentDescriptor){ "heap",  0x1000, 0x0400, true, true,  false };
    proc->segments[3] = (SegmentDescriptor){ "stack", 0x1400, 0x0400, true, true,  false };
}

const SegmentDescriptor *proc_find_segment(const Process *proc, const char *name) {
    if (!proc || !name) return NULL;
    for (int i = 0; i < proc->segment_count; i++) {
        if (strcmp(proc->segments[i].name, name) == 0) {
            return &proc->segments[i];
        }
    }
    return NULL;
}

int proc_terminate(Process *proc, PhysicalMemory *pm, int *out_freed, int max_out) {
    if (!proc) return 0;
    proc->state = PROC_TERMINATED;
    int freed = pm ? pm_free_process_frames(pm, proc->pid, out_freed, max_out) : 0;

    for (int vpn = 0; vpn < MAX_VPNS; vpn++) {
        if (proc->page_table.mapped[vpn]) {
            PageTableEntry *pte = &proc->page_table.entries[vpn];
            pte->valid = false;
            pte->present = false;
            pte->frame = -1;
        }
    }
    return freed;
}

bool proc_is_terminated(const Process *proc) {
    return !proc || proc->state == PROC_TERMINATED;
}

bool proc_clone_cow(Process *parent, int child_pid, const char *child_name, PhysicalMemory *pm, Process *out_child) {
    if (!parent || !pm || !out_child) return false;

    char fallback_name[MAX_NAME_LEN];
    if (!child_name || child_name[0] == '\0') {
        snprintf(fallback_name, sizeof(fallback_name), "Child of %s", parent->name);
        child_name = fallback_name;
    }

    proc_init(out_child, child_pid, child_name, false, parent->page_size, parent->virtual_page_limit);

    for (int vpn = 0; vpn < MAX_VPNS; vpn++) {
        if (!parent->page_table.mapped[vpn]) continue;
        PageTableEntry *p_pte = &parent->page_table.entries[vpn];

        if (!p_pte->valid || p_pte->frame < 0) {
            pt_set_entry(&out_child->page_table, vpn, p_pte);
            continue;
        }

        if (p_pte->write) {
            p_pte->write = false;
            p_pte->is_cow = true;
        }

        pm_share_frame(pm, p_pte->frame, child_pid);
        pt_set_entry(&out_child->page_table, vpn, p_pte);
    }

    out_child->region_count = parent->region_count;
    for (int i = 0; i < parent->region_count; i++) {
        out_child->regions[i] = parent->regions[i];
    }
    return true;
}
