#ifndef TLB_H
#define TLB_H

#include "constants.h"

typedef struct {
    int pid;
    int vpn;
    int frame;
    long long inserted_at;
    long long last_used;
} TLBEntry;

typedef struct {
    int size;
    ReplacePolicy policy;
    int tlb_access_time;
    int memory_access_time;
    bool enabled;
    TLBEntry entries[MAX_TLB_SIZE];
    int count;
    int hits;
    int misses;
    long long logical_clock;
} TLB;

typedef struct {
    int size;
    ReplacePolicy policy;
    bool enabled;
    int hits;
    int misses;
    int total_lookups;
    double hit_ratio;
    double effective_access_time;
    TLBEntry current_entries[MAX_TLB_SIZE];
    int entry_count;
} TLBStats;

void tlb_init(TLB *tlb, int size, ReplacePolicy policy, int tlb_time, int mem_time, bool enabled);
TLBEntry *tlb_lookup(TLB *tlb, int pid, int vpn);
TLBEntry *tlb_insert(TLB *tlb, int pid, int vpn, int frame, bool *out_evicted, TLBEntry *out_evicted_entry);
void tlb_flush(TLB *tlb);
void tlb_flush_process(TLB *tlb, int pid);
void tlb_reset_stats(TLB *tlb);
TLBStats tlb_get_stats(const TLB *tlb);

#endif /* TLB_H */
