#ifndef FAULT_HANDLER_H
#define FAULT_HANDLER_H

#include "constants.h"
#include "mmu.h"
#include "physical_memory.h"
#include "process.h"

typedef struct {
    int id;
    char timestamp[32];
    int pid;
    char process_name[MAX_NAME_LEN];
    long long virtual_address;
    long long physical_address; /* -1 if none */
    char vaddr_hex[32];
    char paddr_hex[32];
    char access_label[16];
    bool success;
    bool tlb_hit;
    FaultType fault_type;
    char os_action[MAX_MSG_LEN];
    char explanation[MAX_MSG_LEN];
    int freed_frames[MAX_FRAMES];
    int freed_count;
} AccessLogEntry;

typedef struct {
    int total_accesses;
    int successful_accesses;
    int total_faults;
    int terminated_processes;
    int fault_counts[8]; /* Indexed by FaultType */
} FaultStats;

typedef struct {
    AccessLogEntry logs[MAX_LOGS]; /* logs[0] is most recent */
    int log_count;
    int log_counter;
    FaultStats stats;
} FaultHandler;

void fh_init(FaultHandler *fh);
void fh_reset(FaultHandler *fh);
void fh_handle_access_result(
    FaultHandler *fh,
    const TranslationResult *res,
    Process *proc,
    PhysicalMemory *pm,
    const char *override_access_label,
    AccessLogEntry *out_entry
);
FaultStats fh_get_stats(const FaultHandler *fh);

#endif /* FAULT_HANDLER_H */
