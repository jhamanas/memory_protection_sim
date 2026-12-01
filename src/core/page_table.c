#include "page_table.h"
#include <string.h>

PageTableEntry pte_default(void) {
    PageTableEntry e = {
        .frame = -1,
        .valid = true,
        .present = true,
        .read = true,
        .write = false,
        .execute = false,
        .user = true,
        .dirty = false,
        .referenced = false,
        .is_cow = false,
        .is_shared = false,
        .region = REGION_CUSTOM
    };
    return e;
}

void pte_get_permission_string(const PageTableEntry *pte, char *buf, size_t buf_size) {
    if (!pte) {
        format_permissions(NULL, buf, buf_size);
        return;
    }
    Permissions p = {
        .read = pte->read,
        .write = pte->write,
        .execute = pte->execute,
        .user = pte->user
    };
    format_permissions(&p, buf, buf_size);
}

void pt_init(PageTable *pt, int pid) {
    if (!pt) return;
    memset(pt, 0, sizeof(*pt));
    pt->pid = pid;
}

PageTableEntry *pt_set_entry(PageTable *pt, int vpn, const PageTableEntry *pte) {
    if (!pt || !pte || vpn < 0 || vpn >= MAX_VPNS) return NULL;
    if (!pt->mapped[vpn]) {
        pt->mapped[vpn] = true;
        pt->count++;
    }
    pt->entries[vpn] = *pte;
    return &pt->entries[vpn];
}

PageTableEntry *pt_get_entry(PageTable *pt, int vpn) {
    if (!pt || vpn < 0 || vpn >= MAX_VPNS || !pt->mapped[vpn]) return NULL;
    return &pt->entries[vpn];
}

const PageTableEntry *pt_get_entry_const(const PageTable *pt, int vpn) {
    if (!pt || vpn < 0 || vpn >= MAX_VPNS || !pt->mapped[vpn]) return NULL;
    return &pt->entries[vpn];
}

bool pt_has_entry(const PageTable *pt, int vpn) {
    if (!pt || vpn < 0 || vpn >= MAX_VPNS) return false;
    return pt->mapped[vpn];
}

bool pt_remove_entry(PageTable *pt, int vpn) {
    if (!pt || vpn < 0 || vpn >= MAX_VPNS || !pt->mapped[vpn]) return false;
    pt->mapped[vpn] = false;
    memset(&pt->entries[vpn], 0, sizeof(pt->entries[vpn]));
    pt->count--;
    return true;
}

void pt_clear(PageTable *pt) {
    if (!pt) return;
    int pid = pt->pid;
    memset(pt, 0, sizeof(*pt));
    pt->pid = pid;
}

int pt_size(const PageTable *pt) {
    return pt ? pt->count : 0;
}

int pt_get_all_entries(const PageTable *pt, PageTableEntryView *out, int max_out) {
    if (!pt || !out || max_out <= 0) return 0;
    int n = 0;
    for (int vpn = 0; vpn < MAX_VPNS && n < max_out; vpn++) {
        if (pt->mapped[vpn]) {
            out[n].vpn = vpn;
            out[n].pte = &pt->entries[vpn];
            n++;
        }
    }
    return n;
}
