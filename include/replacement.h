#ifndef REPLACEMENT_H
#define REPLACEMENT_H

#include "constants.h"
#include "physical_memory.h"

#define MAX_REF_STEPS 256

typedef struct {
    int page;
    bool hit;
    int frames[MAX_FRAMES];
    int frame_count;
    int evicted; /* -1 if none */
} RefSimStep;

typedef struct {
    ReplacePolicy policy;
    int frame_count;
    int page_faults;
    int hits;
    int step_count;
    RefSimStep steps[MAX_REF_STEPS];
} RefSimResult;

typedef struct {
    ReplacePolicy policy;
    long long insertion_times[MAX_FRAMES];
    long long last_access_times[MAX_FRAMES];
    bool has_insertion[MAX_FRAMES];
    bool has_access[MAX_FRAMES];
    long long clock;
} FrameReplacementManager;

bool simulate_reference_string(const int *refs, int ref_len, int frame_count, ReplacePolicy policy, RefSimResult *out);

void frm_init(FrameReplacementManager *frm, ReplacePolicy policy);
void frm_record_allocation(FrameReplacementManager *frm, int frame_number);
void frm_record_access(FrameReplacementManager *frm, int frame_number);
int frm_choose_victim_frame(const FrameReplacementManager *frm, const PhysicalMemory *pm);
void frm_forget_frame(FrameReplacementManager *frm, int frame_number);

#endif /* REPLACEMENT_H */
