#include "fault_handler.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

void fh_init(FaultHandler *fh) {
    if (!fh) return;
    memset(fh, 0, sizeof(*fh));
}

void fh_reset(FaultHandler *fh) {
    fh_init(fh);
}

static void format_now(char *buf, size_t buf_size) {
    time_t now = time(NULL);
    struct tm tm_info;
    if (localtime_r(&now, &tm_info) != NULL) {
        strftime(buf, buf_size, "%H:%M:%S", &tm_info);
    } else {
        snprintf(buf, buf_size, "00:00:00");
    }
}

void fh_handle_access_result(
    FaultHandler *fh,
    const TranslationResult *res,
    Process *proc,
    PhysicalMemory *pm,
    const char *override_access_label,
    AccessLogEntry *out_entry
) {
    if (!fh || !res) return;

    fh->stats.total_accesses++;
    fh->log_counter++;

    AccessLogEntry entry;
    memset(&entry, 0, sizeof(entry));
    entry.id = fh->log_counter;
    format_now(entry.timestamp, sizeof(entry.timestamp));
    entry.pid = proc ? proc->pid : res->fault.pid;
    if (proc) {
        snprintf(entry.process_name, sizeof(entry.process_name), "%s", proc->name);
    } else {
        snprintf(entry.process_name, sizeof(entry.process_name), "PID %d", entry.pid);
    }
    entry.virtual_address = res->virtual_address;
    format_hex(res->virtual_address, 4, entry.vaddr_hex, sizeof(entry.vaddr_hex));
    snprintf(entry.access_label, sizeof(entry.access_label), "%s",
             override_access_label ? override_access_label : access_type_str(res->access_type));
    entry.tlb_hit = res->tlb_hit;

    if (res->success) {
        fh->stats.successful_accesses++;
        entry.success = true;
        entry.physical_address = res->physical_address;
        format_hex(res->physical_address, 4, entry.paddr_hex, sizeof(entry.paddr_hex));
        entry.fault_type = FAULT_NONE;
        snprintf(entry.os_action, sizeof(entry.os_action),
                 "ACCESS_GRANTED: MMU translation verified and allowed.");
        if (res->is_cow_resolved) {
            snprintf(entry.explanation, sizeof(entry.explanation),
                     "Write to Copy-On-Write page resolved: Private frame allocated. Modified successfully.");
        } else {
            snprintf(entry.explanation, sizeof(entry.explanation),
                     "Valid %s access mapped to Frame %d at offset %d.",
                     entry.access_label, res->frame, res->offset);
        }
    } else {
        fh->stats.total_faults++;
        FaultType ftype = res->fault.type != FAULT_NONE ? res->fault.type : FAULT_OUT_OF_BOUNDS;
        if ((int)ftype >= 0 && (int)ftype < 8) {
            fh->stats.fault_counts[(int)ftype]++;
        }

        entry.success = false;
        entry.physical_address = -1;
        snprintf(entry.paddr_hex, sizeof(entry.paddr_hex), "N/A");
        entry.fault_type = ftype;

        bool is_fatal = true;
        switch (ftype) {
            case FAULT_OUT_OF_BOUNDS:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: Process exceeded virtual address space limit. OS forcibly terminated process.");
                break;
            case FAULT_INVALID_PAGE:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: Dereferencing unmapped page (valid = 0, e.g. NULL pointer). OS terminated process.");
                break;
            case FAULT_PROTECTION_VIOLATION:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: Hardware permission check failed (W on R-only or X on NX page). OS terminated process.");
                break;
            case FAULT_PRIVILEGE_VIOLATION:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: User-mode process breached kernel supervisor boundary (U=0). OS terminated process.");
                break;
            case FAULT_SEGMENT_LIMIT:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: Offset exceeded segment limit register. OS terminated process.");
                break;
            case FAULT_PAGE_FAULT:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "PAGE_FAULT (Recoverable): Page valid but not present in RAM. OS scheduled disk fetch.");
                is_fatal = false;
                break;
            default:
                snprintf(entry.os_action, sizeof(entry.os_action),
                         "SIGSEGV: Unknown memory fault. OS terminated process.");
                break;
        }

        if (is_fatal && proc && !proc_is_terminated(proc)) {
            entry.freed_count = proc_terminate(proc, pm, entry.freed_frames, MAX_FRAMES);
            fh->stats.terminated_processes++;

            char reclaimed[128] = " Reclaimed frames: [";
            size_t pos = strlen(reclaimed);
            if (entry.freed_count == 0) {
                snprintf(reclaimed + pos, sizeof(reclaimed) - pos, "none].");
            } else {
                for (int i = 0; i < entry.freed_count && pos + 8 < sizeof(reclaimed); i++) {
                    int written = snprintf(reclaimed + pos, sizeof(reclaimed) - pos,
                                           "%s%d", i > 0 ? ", " : "", entry.freed_frames[i]);
                    if (written > 0) pos += (size_t)written;
                }
                snprintf(reclaimed + pos, sizeof(reclaimed) - pos, "].");
            }
            size_t cur_len = strlen(entry.os_action);
            if (cur_len + 1 < sizeof(entry.os_action)) {
                snprintf(entry.os_action + cur_len, sizeof(entry.os_action) - cur_len, "%s", reclaimed);
            }
        }

        if (res->fault.message[0] != '\0') {
            snprintf(entry.explanation, sizeof(entry.explanation), "%s", res->fault.message);
        } else {
            snprintf(entry.explanation, sizeof(entry.explanation),
                     "Access denied by memory protection subsystem.");
        }
    }

    int shift_count = fh->log_count < MAX_LOGS ? fh->log_count : MAX_LOGS - 1;
    for (int i = shift_count; i > 0; i--) {
        fh->logs[i] = fh->logs[i - 1];
    }
    fh->logs[0] = entry;
    if (fh->log_count < MAX_LOGS) {
        fh->log_count++;
    }

    if (out_entry) {
        *out_entry = entry;
    }
}

FaultStats fh_get_stats(const FaultHandler *fh) {
    FaultStats empty;
    memset(&empty, 0, sizeof(empty));
    return fh ? fh->stats : empty;
}
