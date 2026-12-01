#ifndef PAGE_TABLE_H
#define PAGE_TABLE_H

#include "constants.h"

typedef struct {
    int frame;         /* Physical frame index (-1 if unmapped) */
    bool valid;        /* Part of process's valid address space */
    bool present;      /* Currently resident in physical RAM */
    bool read;
    bool write;
    bool execute;
    bool user;         /* true = User, false = Kernel supervisor */
    bool dirty;
    bool referenced;
    bool is_cow;       /* Copy-On-Write pending */
    bool is_shared;    /* Shared memory page */
    RegionType region;
} PageTableEntry;

typedef struct {
    int pid;
    PageTableEntry entries[MAX_VPNS];
    bool mapped[MAX_VPNS];
    int count;
} PageTable;

typedef struct {
    int vpn;
    const PageTableEntry *pte;
} PageTableEntryView;

PageTableEntry pte_default(void);
void pte_get_permission_string(const PageTableEntry *pte, char *buf, size_t buf_size);

void pt_init(PageTable *pt, int pid);
PageTableEntry *pt_set_entry(PageTable *pt, int vpn, const PageTableEntry *pte);
PageTableEntry *pt_get_entry(PageTable *pt, int vpn);
const PageTableEntry *pt_get_entry_const(const PageTable *pt, int vpn);
bool pt_has_entry(const PageTable *pt, int vpn);
bool pt_remove_entry(PageTable *pt, int vpn);
void pt_clear(PageTable *pt);
int pt_size(const PageTable *pt);
int pt_get_all_entries(const PageTable *pt, PageTableEntryView *out, int max_out);

#endif /* PAGE_TABLE_H */
