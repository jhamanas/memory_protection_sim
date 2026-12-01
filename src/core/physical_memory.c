#include "physical_memory.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void pm_reset_frame(PhysicalFrame *frame) {
    if (!frame) return;
    int num = frame->frame_number;
    free(frame->bytes);
    memset(frame, 0, sizeof(*frame));
    frame->frame_number = num;
    frame->pid = -1;
    frame->vpn = -1;
    frame->is_free = true;
}

static void add_shared_pid(PhysicalFrame *frame, int pid) {
    for (int i = 0; i < frame->shared_pid_count; i++) {
        if (frame->shared_pids[i] == pid) return;
    }
    if (frame->shared_pid_count < MAX_PROCS) {
        frame->shared_pids[frame->shared_pid_count++] = pid;
    }
}

static void remove_shared_pid(PhysicalFrame *frame, int pid) {
    for (int i = 0; i < frame->shared_pid_count; i++) {
        if (frame->shared_pids[i] == pid) {
            for (int j = i; j + 1 < frame->shared_pid_count; j++) {
                frame->shared_pids[j] = frame->shared_pids[j + 1];
            }
            frame->shared_pid_count--;
            return;
        }
    }
}

bool pm_frame_has_pid(const PhysicalFrame *frame, int pid) {
    if (!frame || frame->is_free) return false;
    if (frame->pid == pid) return true;
    for (int i = 0; i < frame->shared_pid_count; i++) {
        if (frame->shared_pids[i] == pid) return true;
    }
    return false;
}

void pm_init(PhysicalMemory *pm, int frame_count, int page_size, int kernel_frames) {
    if (!pm) return;
    if (frame_count < 1) frame_count = DEFAULT_FRAME_COUNT;
    if (frame_count > MAX_FRAMES) frame_count = MAX_FRAMES;

    memset(pm, 0, sizeof(*pm));
    pm->frame_count = frame_count;
    pm->page_size = is_valid_page_size(page_size) ? page_size : DEFAULT_PAGE_SIZE;
    pm->kernel_frames_count = kernel_frames;

    for (int i = 0; i < pm->frame_count; i++) {
        pm->frames[i].frame_number = i;
        pm->frames[i].pid = -1;
        pm->frames[i].vpn = -1;
        pm->frames[i].is_free = true;
    }
    pm_reserve_kernel_frames(pm, pm->kernel_frames_count, 0);
}

void pm_destroy(PhysicalMemory *pm) {
    if (!pm) return;
    for (int i = 0; i < pm->frame_count && i < MAX_FRAMES; i++) {
        pm_reset_frame(&pm->frames[i]);
    }
}

static bool alloc_frame_backing(PhysicalFrame *f, int page_size, const char *label) {
    free(f->bytes);
    f->bytes = (uint8_t *)calloc(1, (size_t)page_size);
    if (!f->bytes) {
        f->alloc_size = 0;
        return false;
    }
    f->alloc_size = (size_t)page_size;
    if (label && label[0] != '\0') {
        size_t n = strlen(label);
        if (n >= f->alloc_size) n = f->alloc_size - 1;
        memcpy(f->bytes, label, n);
    }
    return true;
}

void pm_reserve_kernel_frames(PhysicalMemory *pm, int count, int kernel_pid) {
    if (!pm) return;
    int limit = count < pm->frame_count ? count : pm->frame_count;
    for (int i = 0; i < limit; i++) {
        PhysicalFrame *f = &pm->frames[i];
        char label[MAX_DATA_LEN];
        snprintf(label, sizeof(label), "Kernel Page %d (OS Core)", i);
        if (!alloc_frame_backing(f, pm->page_size, label)) continue;

        f->pid = kernel_pid;
        f->vpn = i;
        f->is_free = false;
        f->is_kernel = true;
        f->ref_count = 1;
        f->shared_pid_count = 0;
        add_shared_pid(f, kernel_pid);
        snprintf(f->data, sizeof(f->data), "%s", label);
    }
}

static bool assign_frame(PhysicalFrame *f, int page_size, int pid, int vpn, bool is_kernel, const char *data) {
    char label[MAX_DATA_LEN];
    if (data && data[0] != '\0') {
        snprintf(label, sizeof(label), "%s", data);
    } else {
        snprintf(label, sizeof(label), "PID %d: Page %d", pid, vpn);
    }

    if (!alloc_frame_backing(f, page_size, label)) {
        return false;
    }

    f->is_free = false;
    f->pid = pid;
    f->vpn = vpn;
    f->is_kernel = is_kernel;
    f->ref_count = 1;
    f->shared_pid_count = 0;
    add_shared_pid(f, pid);
    snprintf(f->data, sizeof(f->data), "%s", label);
    return true;
}

int pm_allocate_frame(PhysicalMemory *pm, int pid, int vpn, bool is_kernel, const char *data) {
    if (!pm) return -1;
    for (int i = 0; i < pm->frame_count; i++) {
        if (pm->frames[i].is_free) {
            if (!assign_frame(&pm->frames[i], pm->page_size, pid, vpn, is_kernel, data)) {
                return -1;
            }
            return i;
        }
    }
    return -1;
}

bool pm_allocate_specific_frame(PhysicalMemory *pm, int frame_number, int pid, int vpn, bool is_kernel, const char *data) {
    PhysicalFrame *f = pm_get_frame(pm, frame_number);
    if (!f || !f->is_free) return false;
    return assign_frame(f, pm->page_size, pid, vpn, is_kernel, data);
}

bool pm_share_frame(PhysicalMemory *pm, int frame_number, int new_pid) {
    PhysicalFrame *f = pm_get_frame(pm, frame_number);
    if (!f || f->is_free) return false;
    f->ref_count += 1;
    add_shared_pid(f, new_pid);
    return true;
}

bool pm_decrement_ref_or_free(PhysicalMemory *pm, int frame_number, int pid) {
    PhysicalFrame *f = pm_get_frame(pm, frame_number);
    if (!f || f->is_free) return false;

    remove_shared_pid(f, pid);
    if (f->ref_count > 0) {
        f->ref_count--;
    }

    if (f->ref_count == 0) {
        pm_reset_frame(f);
        return true;
    }

    if (f->pid == pid) {
        f->pid = f->shared_pid_count > 0 ? f->shared_pids[0] : -1;
    }
    return false;
}

void pm_free_frame(PhysicalMemory *pm, int frame_number) {
    PhysicalFrame *f = pm_get_frame(pm, frame_number);
    if (f) {
        pm_reset_frame(f);
    }
}

int pm_free_process_frames(PhysicalMemory *pm, int pid, int *out_frames, int max_out) {
    if (!pm) return 0;
    int affected = 0;
    for (int i = 0; i < pm->frame_count; i++) {
        PhysicalFrame *f = &pm->frames[i];
        if (!f->is_free && pm_frame_has_pid(f, pid)) {
            pm_decrement_ref_or_free(pm, i, pid);
            if (out_frames && affected < max_out) {
                out_frames[affected] = i;
            }
            affected++;
        }
    }
    return affected;
}

bool pm_read_byte(const PhysicalMemory *pm, int frame_number, int offset, uint8_t *out_byte) {
    const PhysicalFrame *f = pm_get_frame_const(pm, frame_number);
    if (!f || f->is_free || !f->bytes || offset < 0 || (size_t)offset >= f->alloc_size) {
        return false;
    }
    if (out_byte) *out_byte = f->bytes[offset];
    return true;
}

bool pm_write_byte(PhysicalMemory *pm, int frame_number, int offset, uint8_t value) {
    PhysicalFrame *f = pm_get_frame(pm, frame_number);
    if (!f || f->is_free || !f->bytes || offset < 0 || (size_t)offset >= f->alloc_size) {
        return false;
    }
    f->bytes[offset] = value;
    return true;
}

bool pm_copy_frame_bytes(PhysicalMemory *pm, int dst_frame, int src_frame) {
    PhysicalFrame *dst = pm_get_frame(pm, dst_frame);
    const PhysicalFrame *src = pm_get_frame_const(pm, src_frame);
    if (!dst || !src || !dst->bytes || !src->bytes) return false;
    size_t n = dst->alloc_size < src->alloc_size ? dst->alloc_size : src->alloc_size;
    memcpy(dst->bytes, src->bytes, n);
    return true;
}

PhysicalFrame *pm_get_frame(PhysicalMemory *pm, int frame_number) {
    if (!pm || frame_number < 0 || frame_number >= pm->frame_count) return NULL;
    return &pm->frames[frame_number];
}

const PhysicalFrame *pm_get_frame_const(const PhysicalMemory *pm, int frame_number) {
    if (!pm || frame_number < 0 || frame_number >= pm->frame_count) return NULL;
    return &pm->frames[frame_number];
}

bool pm_is_frame_free(const PhysicalMemory *pm, int frame_number) {
    const PhysicalFrame *f = pm_get_frame_const(pm, frame_number);
    return f ? f->is_free : false;
}

MemoryStats pm_get_stats(const PhysicalMemory *pm) {
    MemoryStats stats = {0};
    if (!pm) return stats;

    stats.total_frames = pm->frame_count;
    for (int i = 0; i < pm->frame_count; i++) {
        const PhysicalFrame *f = &pm->frames[i];
        if (f->is_free) {
            stats.free_frames++;
        } else {
            stats.allocated_bytes += f->alloc_size;
            if (f->is_kernel) stats.kernel_frames++;
            else stats.user_frames++;
        }
    }
    stats.used_frames = stats.total_frames - stats.free_frames;
    double raw = stats.total_frames > 0
        ? ((double)stats.used_frames / (double)stats.total_frames) * 100.0
        : 0.0;
    stats.utilization_pct = round(raw * 10.0) / 10.0;
    return stats;
}
