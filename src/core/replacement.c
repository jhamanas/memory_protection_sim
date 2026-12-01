#include "replacement.h"
#include <limits.h>
#include <string.h>

bool simulate_reference_string(const int *refs, int ref_len, int frame_count, ReplacePolicy policy, RefSimResult *out) {
    if (!refs || ref_len <= 0 || ref_len > MAX_REF_STEPS || frame_count <= 0 || frame_count > MAX_FRAMES || !out) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->policy = policy;
    out->frame_count = frame_count;

    int frames[MAX_FRAMES];
    int resident_count = 0;
    int fifo_queue[MAX_FRAMES];
    int fifo_len = 0;
    long long lru_time[MAX_FRAMES];

    for (int i = 0; i < MAX_FRAMES; i++) {
        frames[i] = -1;
        lru_time[i] = 0;
    }

    long long logical_clock = 0;

    for (int r = 0; r < ref_len; r++) {
        int page = refs[r];
        logical_clock++;

        int hit_idx = -1;
        for (int i = 0; i < resident_count; i++) {
            if (frames[i] == page) {
                hit_idx = i;
                break;
            }
        }

        RefSimStep *step = &out->steps[out->step_count++];
        step->page = page;
        step->evicted = -1;

        if (hit_idx != -1) {
            out->hits++;
            if (policy == POLICY_LRU) {
                lru_time[hit_idx] = logical_clock;
            }
            step->hit = true;
        } else {
            out->page_faults++;
            step->hit = false;

            if (resident_count < frame_count) {
                frames[resident_count] = page;
                lru_time[resident_count] = logical_clock;
                fifo_queue[fifo_len++] = page;
                resident_count++;
            } else if (policy == POLICY_FIFO) {
                int evicted = fifo_queue[0];
                for (int j = 0; j + 1 < fifo_len; j++) {
                    fifo_queue[j] = fifo_queue[j + 1];
                }
                fifo_queue[fifo_len - 1] = page;

                for (int i = 0; i < resident_count; i++) {
                    if (frames[i] == evicted) {
                        frames[i] = page;
                        break;
                    }
                }
                step->evicted = evicted;
            } else {
                int lru_idx = 0;
                long long min_t = lru_time[0];
                for (int i = 1; i < resident_count; i++) {
                    if (lru_time[i] < min_t) {
                        min_t = lru_time[i];
                        lru_idx = i;
                    }
                }
                step->evicted = frames[lru_idx];
                frames[lru_idx] = page;
                lru_time[lru_idx] = logical_clock;
            }
        }

        step->frame_count = resident_count;
        for (int i = 0; i < resident_count; i++) {
            step->frames[i] = frames[i];
        }
    }

    return true;
}

void frm_init(FrameReplacementManager *frm, ReplacePolicy policy) {
    if (!frm) return;
    memset(frm, 0, sizeof(*frm));
    frm->policy = policy;
}

void frm_record_allocation(FrameReplacementManager *frm, int frame_number) {
    if (!frm || frame_number < 0 || frame_number >= MAX_FRAMES) return;
    frm->clock++;
    frm->insertion_times[frame_number] = frm->clock;
    frm->last_access_times[frame_number] = frm->clock;
    frm->has_insertion[frame_number] = true;
    frm->has_access[frame_number] = true;
}

void frm_record_access(FrameReplacementManager *frm, int frame_number) {
    if (!frm || frame_number < 0 || frame_number >= MAX_FRAMES) return;
    frm->clock++;
    frm->last_access_times[frame_number] = frm->clock;
    frm->has_access[frame_number] = true;
}

int frm_choose_victim_frame(const FrameReplacementManager *frm, const PhysicalMemory *pm) {
    if (!frm || !pm) return -1;

    int candidates[MAX_FRAMES];
    int cand_count = 0;
    for (int i = 0; i < pm->frame_count; i++) {
        const PhysicalFrame *f = pm_get_frame_const(pm, i);
        if (f && !f->is_free && !f->is_kernel) {
            candidates[cand_count++] = i;
        }
    }
    if (cand_count == 0) return -1;

    int victim = candidates[0];
    long long min_time = LLONG_MAX;

    if (frm->policy == POLICY_FIFO) {
        for (int i = 0; i < cand_count; i++) {
            int fn = candidates[i];
            long long t = frm->has_insertion[fn] ? frm->insertion_times[fn] : LLONG_MAX;
            if (t < min_time) {
                min_time = t;
                victim = fn;
            }
        }
    } else {
        for (int i = 0; i < cand_count; i++) {
            int fn = candidates[i];
            long long t = frm->has_access[fn] ? frm->last_access_times[fn] : LLONG_MAX;
            if (t < min_time) {
                min_time = t;
                victim = fn;
            }
        }
    }

    return victim;
}

void frm_forget_frame(FrameReplacementManager *frm, int frame_number) {
    if (!frm || frame_number < 0 || frame_number >= MAX_FRAMES) return;
    frm->has_insertion[frame_number] = false;
    frm->has_access[frame_number] = false;
    frm->insertion_times[frame_number] = 0;
    frm->last_access_times[frame_number] = 0;
}
