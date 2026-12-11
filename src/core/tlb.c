#include "tlb.h"
#include <math.h>
#include <string.h>

void tlb_init(TLB *tlb, int size, ReplacePolicy policy, int tlb_time, int mem_time, bool enabled) {
    if (!tlb) return;
    memset(tlb, 0, sizeof(*tlb));
    if (size < MIN_TLB_SIZE) size = DEFAULT_TLB_SIZE;
    if (size > MAX_TLB_SIZE) size = MAX_TLB_SIZE;
    tlb->size = size;
    tlb->policy = policy;
    tlb->tlb_access_time = tlb_time > 0 ? tlb_time : DEFAULT_TLB_ACCESS_TIME;
    tlb->memory_access_time = mem_time > 0 ? mem_time : DEFAULT_MEMORY_ACCESS_TIME;
    tlb->enabled = enabled;
}

TLBEntry *tlb_lookup(TLB *tlb, int pid, int vpn) {
    if (!tlb || !tlb->enabled) return NULL;
    tlb->logical_clock++;

    for (int i = 0; i < tlb->count; i++) {
        if (tlb->entries[i].pid == pid && tlb->entries[i].vpn == vpn) {
            tlb->hits++;
            tlb->entries[i].last_used = tlb->logical_clock;
            return &tlb->entries[i];
        }
    }

    tlb->misses++;
    return NULL;
}

TLBEntry *tlb_insert(TLB *tlb, int pid, int vpn, int frame, bool *out_evicted, TLBEntry *out_evicted_entry) {
    if (out_evicted) *out_evicted = false;
    if (!tlb || !tlb->enabled) return NULL;

    tlb->logical_clock++;

    for (int i = 0; i < tlb->count; i++) {
        if (tlb->entries[i].pid == pid && tlb->entries[i].vpn == vpn) {
            tlb->entries[i].frame = frame;
            tlb->entries[i].last_used = tlb->logical_clock;
            return &tlb->entries[i];
        }
    }

    if (tlb->count >= tlb->size && tlb->count > 0) {
        int victim = 0;
        if (tlb->policy == POLICY_FIFO) {
            long long min_ins = tlb->entries[0].inserted_at;
            for (int i = 1; i < tlb->count; i++) {
                if (tlb->entries[i].inserted_at < min_ins) {
                    min_ins = tlb->entries[i].inserted_at;
                    victim = i;
                }
            }
        } else {
            long long min_used = tlb->entries[0].last_used;
            for (int i = 1; i < tlb->count; i++) {
                if (tlb->entries[i].last_used < min_used) {
                    min_used = tlb->entries[i].last_used;
                    victim = i;
                }
            }
        }

        if (out_evicted) *out_evicted = true;
        if (out_evicted_entry) *out_evicted_entry = tlb->entries[victim];

        for (int j = victim; j + 1 < tlb->count; j++) {
            tlb->entries[j] = tlb->entries[j + 1];
        }
        tlb->count--;
    }

    TLBEntry *slot = &tlb->entries[tlb->count++];
    slot->pid = pid;
    slot->vpn = vpn;
    slot->frame = frame;
    slot->inserted_at = tlb->logical_clock;
    slot->last_used = tlb->logical_clock;
    return slot;
}

void tlb_flush(TLB *tlb) {
    if (!tlb) return;
    tlb->count = 0;
}

void tlb_flush_process(TLB *tlb, int pid) {
    if (!tlb) return;
    int write_idx = 0;
    for (int i = 0; i < tlb->count; i++) {
        if (tlb->entries[i].pid != pid) {
            tlb->entries[write_idx++] = tlb->entries[i];
        }
    }
    tlb->count = write_idx;
}

void tlb_reset_stats(TLB *tlb) {
    if (!tlb) return;
    tlb->hits = 0;
    tlb->misses = 0;
    tlb->logical_clock = 0;
}

TLBStats tlb_get_stats(const TLB *tlb) {
    TLBStats stats;
    memset(&stats, 0, sizeof(stats));
    if (!tlb) return stats;

    int total = tlb->hits + tlb->misses;
    double ratio = total > 0 ? ((double)tlb->hits / (double)total) : 0.0;
    double hit_time = (double)(tlb->tlb_access_time + tlb->memory_access_time);
    double miss_time = (double)(tlb->tlb_access_time + 2 * tlb->memory_access_time);
    double eat = (ratio * hit_time) + ((1.0 - ratio) * miss_time);

    stats.size = tlb->size;
    stats.policy = tlb->policy;
    stats.enabled = tlb->enabled;
    stats.hits = tlb->hits;
    stats.misses = tlb->misses;
    stats.total_lookups = total;
    stats.hit_ratio = round(ratio * 1000.0) / 10.0;
    stats.effective_access_time = round(eat * 100.0) / 100.0;
    stats.entry_count = tlb->count;
    for (int i = 0; i < tlb->count; i++) {
        stats.current_entries[i] = tlb->entries[i];
    }
    return stats;
}
