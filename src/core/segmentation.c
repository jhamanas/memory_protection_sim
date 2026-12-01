#include "segmentation.h"
#include <stdio.h>
#include <string.h>

static TranslationStep *push_seg_step(TranslationResult *res, int step_num, const char *name, StepResultKind kind) {
    if (!res || res->step_count >= MAX_STEPS) return NULL;
    TranslationStep *s = &res->steps[res->step_count++];
    memset(s, 0, sizeof(*s));
    s->step = step_num;
    s->frame = -1;
    s->new_frame = -1;
    s->old_frame = -1;
    s->physical_address = -1;
    s->result = kind;
    snprintf(s->name, sizeof(s->name), "%s", name);
    return s;
}

void seg_translate_and_access(
    const Process *proc,
    const char *segment_name,
    int offset,
    AccessType access_type,
    TranslationResult *out
) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->pid = proc ? proc->pid : -1;
    out->virtual_address = offset;
    out->physical_address = -1;
    out->vpn = -1;
    out->offset = offset;
    out->frame = -1;
    out->access_type = access_type;
    if (segment_name) {
        snprintf(out->segment_name, sizeof(out->segment_name), "%s", segment_name);
    }

    /* Step 1: Segment Descriptor Lookup */
    {
        TranslationStep *s = push_seg_step(out, 1, "SEGMENT_LOOKUP", STEP_INFO);
        if (s) {
            snprintf(s->description, sizeof(s->description),
                     "Locate Segment '%s' in Process %d Segment Table.",
                     segment_name ? segment_name : "", proc ? proc->pid : -1);
        }
    }

    const SegmentDescriptor *seg = proc ? proc_find_segment(proc, segment_name) : NULL;
    if (!seg) {
        TranslationStep *s = push_seg_step(out, 1, "SEGMENT_LOOKUP", STEP_FAIL);
        if (s) {
            snprintf(s->description, sizeof(s->description),
                     "Segment '%s' does not exist in process descriptor table.",
                     segment_name ? segment_name : "");
        }
        out->fault.type = FAULT_INVALID_PAGE;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Segmentation Fault: Undefined segment '%s'.",
                 segment_name ? segment_name : "");
        out->fault.pid = proc ? proc->pid : -1;
        out->fault.virtual_address = offset;
        out->fault.access_type = access_type;
        return;
    }

    {
        char bhex[32], lhex[32];
        format_hex(seg->base, 4, bhex, sizeof(bhex));
        format_hex(seg->limit, 4, lhex, sizeof(lhex));
        TranslationStep *s = push_seg_step(out, 1, "SEGMENT_LOOKUP", STEP_PASS);
        if (s) {
            s->base = seg->base;
            s->limit = seg->limit;
            snprintf(s->description, sizeof(s->description),
                     "Found Segment '%s': Base=%s, Limit=%dB (%s), Perms=[%c%c%c]",
                     seg->name, bhex, seg->limit, lhex,
                     seg->read ? 'R' : '-', seg->write ? 'W' : '-', seg->execute ? 'X' : '-');
        }
    }

    /* Step 2: Limit / Bounds Check */
    if (offset < 0 || offset >= seg->limit) {
        char ohex[32], lhex[32];
        format_hex(offset, 4, ohex, sizeof(ohex));
        format_hex(seg->limit, 4, lhex, sizeof(lhex));
        TranslationStep *s = push_seg_step(out, 2, "LIMIT_CHECK", STEP_FAIL);
        if (s) {
            s->offset = offset;
            s->limit = seg->limit;
            snprintf(s->description, sizeof(s->description),
                     "Limit Violation! Offset %d (%s) >= Segment Limit %d (%s). Access trapped!",
                     offset, ohex, seg->limit, lhex);
        }
        out->fault.type = FAULT_SEGMENT_LIMIT;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Segmentation Fault: Offset %d exceeds segment '%s' limit %d.",
                 offset, seg->name, seg->limit);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = offset;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_seg_step(out, 2, "LIMIT_CHECK", STEP_PASS);
        if (s) {
            s->offset = offset;
            s->limit = seg->limit;
            snprintf(s->description, sizeof(s->description),
                     "Limit check passed: Offset %d < Limit %d.", offset, seg->limit);
        }
    }

    /* Step 3: Permission Check */
    bool perm_pass = false;
    const char *fail_msg = "";
    if (access_type == ACCESS_READ) {
        if (seg->read) perm_pass = true;
        else fail_msg = "Read permission bit is 0 (R=0).";
    } else if (access_type == ACCESS_WRITE) {
        if (seg->write) perm_pass = true;
        else fail_msg = "Write permission denied! Segment is Read-Only (W=0).";
    } else if (access_type == ACCESS_EXECUTE) {
        if (seg->execute) perm_pass = true;
        else fail_msg = "Execution denied! Segment is Non-Executable (X=0).";
    }

    if (!perm_pass) {
        TranslationStep *s = push_seg_step(out, 3, "PERMISSION_CHECK", STEP_FAIL);
        if (s) {
            snprintf(s->permissions, sizeof(s->permissions), "%c%c%c",
                     seg->read ? 'r' : '-', seg->write ? 'w' : '-', seg->execute ? 'x' : '-');
            snprintf(s->description, sizeof(s->description), "Protection Fault: %s", fail_msg);
        }
        out->fault.type = FAULT_PROTECTION_VIOLATION;
        snprintf(out->fault.message, sizeof(out->fault.message),
                 "Protection Violation: Denied %s access on segment '%s'.",
                 access_type_str(access_type), seg->name);
        out->fault.pid = proc->pid;
        out->fault.virtual_address = offset;
        out->fault.access_type = access_type;
        return;
    }

    {
        TranslationStep *s = push_seg_step(out, 3, "PERMISSION_CHECK", STEP_PASS);
        if (s) {
            snprintf(s->description, sizeof(s->description),
                     "Permission check passed for %s.", access_type_str(access_type));
        }
    }

    /* Step 4: Physical Address = Base + Offset */
    long long physical_address = (long long)seg->base + offset;
    out->physical_address = physical_address;

    {
        char bhex[32], ohex[32], phex[32];
        format_hex(seg->base, 4, bhex, sizeof(bhex));
        format_hex(offset, 4, ohex, sizeof(ohex));
        format_hex(physical_address, 4, phex, sizeof(phex));
        TranslationStep *s = push_seg_step(out, 4, "COMPUTE_PHYSICAL_ADDRESS", STEP_PASS);
        if (s) {
            s->base = seg->base;
            s->offset = offset;
            s->physical_address = physical_address;
            snprintf(s->description, sizeof(s->description),
                     "Physical Address = Base (%s) + Offset (%s) = %s (%lld)",
                     bhex, ohex, phex, physical_address);
        }
    }

    out->success = true;
}
