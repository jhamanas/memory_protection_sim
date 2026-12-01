#ifndef PROCESS_H
#define PROCESS_H

#include "constants.h"
#include "page_table.h"
#include "physical_memory.h"

typedef struct {
    char name[32];
    int base;
    int limit;
    bool read;
    bool write;
    bool execute;
} SegmentDescriptor;

typedef struct {
    RegionType type;
    char name[32];
    int start_vpn;
    int page_count;
    Permissions perms;
} RegionInfo;

typedef struct {
    int pid;
    char name[MAX_NAME_LEN];
    ProcessState state;
    bool is_kernel;
    PageTable page_table;
    SegmentDescriptor segments[MAX_SEGMENTS];
    int segment_count;
    int virtual_page_limit;
    int page_size;
    RegionInfo regions[MAX_REGIONS];
    int region_count;
    char color[16];
} Process;

void proc_init(Process *proc, int pid, const char *name, bool is_kernel, int page_size, int virtual_page_limit);
bool proc_allocate_region(Process *proc, RegionType region_type, int start_vpn, int page_count, const Permissions *perms_opt, PhysicalMemory *pm);
void proc_setup_standard_regions(Process *proc, PhysicalMemory *pm);
void proc_setup_standard_segments(Process *proc);
const SegmentDescriptor *proc_find_segment(const Process *proc, const char *name);
int proc_terminate(Process *proc, PhysicalMemory *pm, int *out_freed, int max_out);
bool proc_is_terminated(const Process *proc);
bool proc_clone_cow(Process *parent, int child_pid, const char *child_name, PhysicalMemory *pm, Process *out_child);

#endif /* PROCESS_H */
