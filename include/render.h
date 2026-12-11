#ifndef RENDER_H
#define RENDER_H

#include "constants.h"
#include "fault_handler.h"
#include "mmu.h"
#include "physical_memory.h"
#include "process.h"
#include "syscalls.h"
#include "tlb.h"
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    PAD_LEFT = 0,
    PAD_RIGHT,
    PAD_CENTER
} PadAlign;

typedef struct {
    const char *name;
    const char *usage;
    const char *description;
    const char *details;
} CommandHelpEntry;

void strip_ansi(const char *src, char *dst, size_t dst_sz);
int visible_width(const char *text);
void pad_visible(const char *text, int width, PadAlign align, char *out, size_t out_sz);

char *render_color(const char *text, const char *ansi_code, bool enable, char *buf, size_t buf_sz);

char *render_config(const SimConfig *cfg, bool enable_color);
char *render_help(const CommandHelpEntry *entries, int count, const char *specific_cmd, bool enable_color);
char *render_access_short(const TranslationResult *res, const char *os_action, bool enable_color);
char *render_trace(const TranslationResult *res, const char *proc_name, const char *os_action, bool enable_color);
char *render_process_list(const SimSession *sess, bool enable_color);
char *render_page_table(const Process *proc, bool enable_color);
char *render_segment_table(const Process *proc, bool enable_color);
char *render_memory_map(const PhysicalMemory *pm, bool enable_color);
char *render_tlb(const TLB *tlb, bool enable_color);
char *render_stats(const FaultStats *fault_stats, const TLBStats *tlb_stats, const MemoryStats *mem_stats, bool enable_color);
char *render_log(const AccessLogEntry *logs, int total_logs, int count, bool enable_color);

#endif /* RENDER_H */
