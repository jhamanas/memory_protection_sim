#include "render.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ANSI_RESET  "\x1b[0m"
#define ANSI_BOLD   "\x1b[1m"
#define ANSI_DIM    "\x1b[2m"
#define ANSI_RED    "\x1b[31m"
#define ANSI_GREEN  "\x1b[32m"
#define ANSI_YELLOW "\x1b[33m"
#define ANSI_CYAN   "\x1b[36m"

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_init(StrBuf *sb) {
    sb->cap = 1024;
    sb->len = 0;
    sb->data = (char *)malloc(sb->cap);
    if (sb->data) sb->data[0] = '\0';
}

static void sb_ensure(StrBuf *sb, size_t extra) {
    if (!sb->data) return;
    if (sb->len + extra + 1 <= sb->cap) return;
    size_t new_cap = sb->cap;
    while (sb->len + extra + 1 > new_cap) new_cap *= 2;
    char *p = (char *)realloc(sb->data, new_cap);
    if (p) {
        sb->data = p;
        sb->cap = new_cap;
    }
}

static void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    if (!sb->data) return;
    va_list ap;
    va_start(ap, fmt);
    int needed = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (needed < 0) return;

    sb_ensure(sb, (size_t)needed);
    va_start(ap, fmt);
    vsnprintf(sb->data + sb->len, sb->cap - sb->len, fmt, ap);
    va_end(ap);
    sb->len += (size_t)needed;
}

static void sb_append_color(StrBuf *sb, const char *code, const char *text, bool enable) {
    if (!enable) {
        sb_appendf(sb, "%s", text ? text : "");
    } else {
        sb_appendf(sb, "%s%s%s", code, text ? text : "", ANSI_RESET);
    }
}

char *render_color(const char *text, const char *ansi_code, bool enable, char *buf, size_t buf_sz) {
    if (!buf || buf_sz == 0) return buf;
    if (!enable) {
        snprintf(buf, buf_sz, "%s", text ? text : "");
    } else {
        snprintf(buf, buf_sz, "%s%s%s", ansi_code, text ? text : "", ANSI_RESET);
    }
    return buf;
}

void strip_ansi(const char *src, char *dst, size_t dst_sz) {
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t di = 0;
    for (size_t si = 0; src[si] != '\0' && di + 1 < dst_sz;) {
        if (src[si] == '\x1b' && src[si + 1] == '[') {
            size_t j = si + 2;
            while (src[j] != '\0' && (isdigit((unsigned char)src[j]) || src[j] == ';')) j++;
            if (src[j] == 'm') {
                si = j + 1;
                continue;
            }
        }
        dst[di++] = src[si++];
    }
    dst[di] = '\0';
}

int visible_width(const char *text) {
    if (!text) return 0;
    int width = 0;
    for (size_t i = 0; text[i] != '\0';) {
        if (text[i] == '\x1b' && text[i + 1] == '[') {
            size_t j = i + 2;
            while (text[j] != '\0' && (isdigit((unsigned char)text[j]) || text[j] == ';')) j++;
            if (text[j] == 'm') {
                i = j + 1;
                continue;
            }
        }
        unsigned char uc = (unsigned char)text[i];
        if ((uc & 0xC0) != 0x80) {
            width++;
        }
        i++;
    }
    return width;
}

void pad_visible(const char *text, int width, PadAlign align, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    const char *src = text ? text : "";
    int vlen = visible_width(src);
    int diff = width > vlen ? (width - vlen) : 0;
    int left = 0;
    int right = 0;

    if (align == PAD_RIGHT) {
        left = diff;
    } else if (align == PAD_CENTER) {
        left = diff / 2;
        right = diff - left;
    } else {
        right = diff;
    }

    size_t pos = 0;
    for (int i = 0; i < left && pos + 1 < out_sz; i++) out[pos++] = ' ';
    size_t slen = strlen(src);
    if (slen > out_sz - 1 - pos) slen = out_sz - 1 - pos;
    memcpy(out + pos, src, slen);
    pos += slen;
    for (int i = 0; i < right && pos + 1 < out_sz; i++) out[pos++] = ' ';
    out[pos] = '\0';
}

static int offset_bits_for_page_size(int ps) {
    if (ps == 256) return 8;
    if (ps == 1024) return 10;
    return 12;
}

char *render_config(const SimConfig *cfg, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    if (enable_color) sb_appendf(&sb, "%s%s=== System Configuration ===%s\n", ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    else sb_appendf(&sb, "=== System Configuration ===\n");

    char mode_buf[64], tlb_buf[64], nx_buf[64];
    render_color(sim_mode_str(cfg->mode), ANSI_BOLD, enable_color, mode_buf, sizeof(mode_buf));
    render_color(cfg->tlb ? "ENABLED" : "DISABLED", cfg->tlb ? ANSI_GREEN : ANSI_YELLOW, enable_color, tlb_buf, sizeof(tlb_buf));
    render_color(cfg->nx ? "ENFORCED" : "DISABLED", cfg->nx ? ANSI_GREEN : ANSI_RED, enable_color, nx_buf, sizeof(nx_buf));

    double ram_kb = ((double)cfg->frames * (double)cfg->page_size) / 1024.0;
    sb_appendf(&sb, "  Mode:             %s\n", mode_buf);
    sb_appendf(&sb, "  Page Size:        %d bytes (%d offset bits)\n", cfg->page_size, offset_bits_for_page_size(cfg->page_size));
    sb_appendf(&sb, "  Physical Frames:  %d (%g KB RAM)\n", cfg->frames, ram_kb);
    sb_appendf(&sb, "  TLB Cache:        %s\n", tlb_buf);
    sb_appendf(&sb, "  TLB Size:         %d entries\n", cfg->tlb_size);
    sb_appendf(&sb, "  TLB Policy:       %s\n", replace_policy_str(cfg->tlb_policy));
    sb_appendf(&sb, "  TLB Latency:      %d ns\n", cfg->tlb_time);
    sb_appendf(&sb, "  Memory Latency:   %d ns\n", cfg->mem_time);
    sb_appendf(&sb, "  Page Replacement: %s\n", replace_policy_str(cfg->replace));
    sb_appendf(&sb, "  NX Bit (No-Exec): %s\n", nx_buf);
    sb_appendf(&sb, "  Color Mode:       %s", cfg->color ? "ANSI" : "Plain Text");
    return sb.data;
}

static const CommandHelpEntry *find_help_entry(const CommandHelpEntry *entries, int count, const char *name) {
    for (int i = 0; i < count; i++) {
        const char *a = entries[i].name;
        const char *b = name;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            a++;
            b++;
        }
        if (*a == '\0' && *b == '\0') return &entries[i];
    }
    return NULL;
}

char *render_help(const CommandHelpEntry *entries, int count, const char *specific_cmd, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    if (specific_cmd && specific_cmd[0] != '\0') {
        const CommandHelpEntry *e = find_help_entry(entries, count, specific_cmd);
        if (!e) {
            char err[160];
            snprintf(err, sizeof(err), "No help available for unknown command '%s'.", specific_cmd);
            sb_append_color(&sb, ANSI_RED, err, enable_color);
            return sb.data;
        }
        if (enable_color) sb_appendf(&sb, "%s%sCOMMAND: %s%s\n", ANSI_BOLD, ANSI_CYAN, specific_cmd, ANSI_RESET);
        else sb_appendf(&sb, "COMMAND: %s\n", specific_cmd);

        char lbl1[64], lbl2[64], lbl3[64];
        render_color("Usage:", ANSI_BOLD, enable_color, lbl1, sizeof(lbl1));
        render_color("Description:", ANSI_BOLD, enable_color, lbl2, sizeof(lbl2));
        render_color("Details:", ANSI_BOLD, enable_color, lbl3, sizeof(lbl3));
        sb_appendf(&sb, "  %s       %s\n", lbl1, e->usage);
        sb_appendf(&sb, "  %s %s\n", lbl2, e->description);
        if (e->details && e->details[0] != '\0') {
            sb_appendf(&sb, "  %s     %s\n", lbl3, e->details);
        }
        return sb.data;
    }

    if (enable_color) {
        sb_appendf(&sb, "%s%s=== Memory Protection Simulator - Command Reference ===%s\n\n",
                   ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    } else {
        sb_appendf(&sb, "=== Memory Protection Simulator - Command Reference ===\n\n");
    }

    struct CatGroup {
        const char *title;
        const char *cmds[8];
        int n;
    } groups[] = {
        { "[Setup & Configuration]", { "help", "config", "reset" }, 3 },
        { "[Process Management]",    { "create", "kill", "ps", "fork", "protect", "share" }, 6 },
        { "[Memory Access]",         { "read", "write", "exec", "trace", "access" }, 5 },
        { "[Hardware Inspection]",   { "pt", "seg", "mem", "tlb", "log", "stats" }, 6 },
        { "[Scenarios & Scripts]",   { "scenario", "run", "export" }, 3 },
        { "[Session Utility]",       { "history", "clear", "exit", "quit" }, 4 }
    };

    for (size_t g = 0; g < sizeof(groups) / sizeof(groups[0]); g++) {
        if (enable_color) sb_appendf(&sb, "%s%s%s%s\n", ANSI_BOLD, ANSI_YELLOW, groups[g].title, ANSI_RESET);
        else sb_appendf(&sb, "%s\n", groups[g].title);

        for (int c = 0; c < groups[g].n; c++) {
            const CommandHelpEntry *e = find_help_entry(entries, count, groups[g].cmds[c]);
            if (e) {
                char pad[64];
                snprintf(pad, sizeof(pad), "%-36s", e->usage);
                sb_appendf(&sb, "  ");
                sb_append_color(&sb, ANSI_CYAN, pad, enable_color);
                sb_appendf(&sb, " %s\n", e->description);
            }
        }
        sb_appendf(&sb, "\n");
    }

    char hint[64];
    render_color("help <command>", ANSI_BOLD, enable_color, hint, sizeof(hint));
    sb_appendf(&sb, "Type %s for detailed parameter usage.", hint);
    return sb.data;
}

char *render_access_short(const TranslationResult *res, const char *os_action, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    char vhex[32];
    format_hex(res->virtual_address >= 0 ? res->virtual_address : 0, 4, vhex, sizeof(vhex));

    if (res->success) {
        char tag[32];
        render_color("[OK]", ANSI_GREEN, enable_color, tag, sizeof(tag));

        char ohex[32], phex[32];
        format_hex(res->offset >= 0 ? res->offset : 0, 3, ohex, sizeof(ohex));
        format_hex(res->physical_address >= 0 ? res->physical_address : 0, 4, phex, sizeof(phex));

        if (res->segment_name[0] != '\0') {
            sb_appendf(&sb, "%s pid=%d %s %s -> segment '%s', offset %s -> physical %s",
                       tag, res->pid, access_type_str(res->access_type), vhex,
                       res->segment_name, ohex, phex);
        } else {
            int ps = res->page_size > 0 ? res->page_size : DEFAULT_PAGE_SIZE;
            int vpn = res->vpn >= 0 ? res->vpn : (int)(res->virtual_address / ps);
            sb_appendf(&sb, "%s pid=%d %s %s -> page %d, offset %s -> frame %d -> physical %s (%s)",
                       tag, res->pid, access_type_str(res->access_type), vhex,
                       vpn, ohex, res->frame, phex,
                       res->tlb_hit ? "TLB: HIT" : "TLB: MISS");
        }
    } else {
        char tag[32];
        render_color("[DENIED]", ANSI_RED, enable_color, tag, sizeof(tag));
        const char *ftype = res->fault.type != FAULT_NONE ? fault_type_str(res->fault.type) : "FAULT";
        const char *reason = res->fault.message[0] ? res->fault.message : "Access denied";
        sb_appendf(&sb, "%s pid=%d %s %s -> %s - %s",
                   tag, res->pid, access_type_str(res->access_type), vhex, ftype, reason);
        if (os_action && os_action[0] != '\0') {
            sb_appendf(&sb, "\nOS action: %s", os_action);
        }
    }
    return sb.data;
}

static void format_step_desc(const TranslationStep *step, const TranslationResult *res, char *buf, size_t buf_sz) {
    int ps = res->page_size > 0 ? res->page_size : DEFAULT_PAGE_SIZE;
    if (strcmp(step->name, "SPLIT_ADDRESS") == 0) {
        snprintf(buf, buf_sz, "Split: page=%d, offset=%d (page size %d)", step->vpn, step->offset, ps);
    } else if (strcmp(step->name, "BOUNDS_CHECK") == 0) {
        snprintf(buf, buf_sz, "Bounds check: page %d %s %d pages",
                 step->vpn, step->result == STEP_PASS ? "<" : ">=", step->limit);
    } else if (strcmp(step->name, "TLB_LOOKUP") == 0) {
        if (step->has_frame) snprintf(buf, buf_sz, "TLB lookup: HIT (frame=%d)", step->frame);
        else snprintf(buf, buf_sz, "TLB lookup: MISS");
    } else if (strcmp(step->name, "VALID_CHECK") == 0) {
        if (step->result == STEP_PASS) {
            if (step->has_frame) snprintf(buf, buf_sz, "Page table walk: frame=%d", step->frame);
            else snprintf(buf, buf_sz, "Page table walk: frame=None");
        } else {
            snprintf(buf, buf_sz, "Page table walk: invalid page (valid=0)");
        }
    } else if (strcmp(step->name, "PRESENT_CHECK") == 0) {
        snprintf(buf, buf_sz, "%s",
                 step->result == STEP_PASS ? "Valid bit = 1, Present bit = 1" : "Valid bit = 1, Present bit = 0 (PAGE FAULT)");
    } else if (strcmp(step->name, "PRIVILEGE_CHECK") == 0) {
        if (step->result == STEP_PASS) {
            snprintf(buf, buf_sz, "%s", step->user_bit ? "Privilege: user page" : "Privilege: supervisor mode");
        } else {
            snprintf(buf, buf_sz, "Privilege: user touching kernel page");
        }
    } else if (strcmp(step->name, "PERMISSION_CHECK") == 0) {
        if (step->result == STEP_PASS) {
            snprintf(buf, buf_sz, "Permission: allowed %s", access_type_str(res->access_type));
        } else {
            char ac = res->access_type == ACCESS_WRITE ? 'W' : (res->access_type == ACCESS_READ ? 'R' : 'X');
            char compact[16] = {0};
            size_t ci = 0;
            for (size_t i = 0; step->permissions[i] && ci + 1 < sizeof(compact); i++) {
                if (!isspace((unsigned char)step->permissions[i])) {
                    compact[ci++] = (char)tolower((unsigned char)step->permissions[i]);
                }
            }
            if (ci == 0) snprintf(compact, sizeof(compact), "r-x");
            snprintf(buf, buf_sz, "Permission: need %c, page has %s", ac, compact);
        }
    } else if (strcmp(step->name, "COW_DETECTION") == 0 || strcmp(step->name, "COW_RESOLVED") == 0) {
        int fn = step->new_frame >= 0 ? step->new_frame : res->frame;
        snprintf(buf, buf_sz, "Copy-On-Write: duplicated to frame %d", fn);
    } else if (strcmp(step->name, "COMPUTE_PHYSICAL_ADDRESS") == 0) {
        char bhex[32], ohex[32], phex[32];
        format_hex(step->base, 4, bhex, sizeof(bhex));
        format_hex(step->offset, 4, ohex, sizeof(ohex));
        format_hex(step->physical_address, 4, phex, sizeof(phex));
        if (res->segment_name[0] != '\0') {
            snprintf(buf, buf_sz, "Compute: Base %s + Offset %s = %s", bhex, ohex, phex);
        } else {
            snprintf(buf, buf_sz, "Compute: frame %d * %d + %d = %s",
                     step->frame, step->page_size > 0 ? step->page_size : 4096, step->offset, phex);
        }
    } else if (strcmp(step->name, "UPDATE_TRACKING_BITS") == 0) {
        snprintf(buf, buf_sz, "Update: ref=1%s", step->dirty ? ", dirty=1" : "");
    } else {
        snprintf(buf, buf_sz, "%s", step->description);
    }
}

char *render_trace(const TranslationResult *res, const char *proc_name, const char *os_action, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    char vhex[32];
    format_hex(res->virtual_address, 4, vhex, sizeof(vhex));
    sb_appendf(&sb, "ACCESS  pid=%d (%s)  %s  vaddr=%s\n",
               res->pid, proc_name ? proc_name : "process", access_type_str(res->access_type), vhex);

    sb_appendf(&sb, "┌────┬────────────────────────────────────────────┬────────┐\n");
    sb_appendf(&sb, "│ #  │ Step                                       │ Result │\n");
    sb_appendf(&sb, "├────┼────────────────────────────────────────────┼────────┤\n");

    const int c1 = 4, c2 = 44, c3 = 8;
    for (int i = 0; i < res->step_count; i++) {
        const TranslationStep *st = &res->steps[i];
        char num_raw[16], num_pad[32];
        snprintf(num_raw, sizeof(num_raw), "%d", st->step);
        pad_visible(num_raw, c1 - 2, PAD_LEFT, num_pad, sizeof(num_pad));

        char desc[256];
        format_step_desc(st, res, desc, sizeof(desc));
        if ((int)strlen(desc) > c2 - 2) {
            desc[c2 - 5] = '.';
            desc[c2 - 4] = '.';
            desc[c2 - 3] = '.';
            desc[c2 - 2] = '\0';
        }
        char desc_pad[256];
        pad_visible(desc, c2 - 2, PAD_LEFT, desc_pad, sizeof(desc_pad));

        char icon[32];
        if (st->result == STEP_PASS) render_color("✔", ANSI_GREEN, enable_color, icon, sizeof(icon));
        else if (st->result == STEP_FAIL) render_color("✘", ANSI_RED, enable_color, icon, sizeof(icon));
        else render_color("ℹ", ANSI_CYAN, enable_color, icon, sizeof(icon));

        char icon_in[40], res_pad[64];
        snprintf(icon_in, sizeof(icon_in), " %s", icon);
        pad_visible(icon_in, c3 - 2, PAD_CENTER, res_pad, sizeof(res_pad));

        sb_appendf(&sb, "│ %s │ %s │ %s │\n", num_pad, desc_pad, res_pad);
    }

    sb_appendf(&sb, "└────┴────────────────────────────────────────────┴────────┘\n");

    if (res->success) {
        char tag[32], phex[32], phex_bold[64];
        render_color("[OK]", ANSI_GREEN, enable_color, tag, sizeof(tag));
        format_hex(res->physical_address, 4, phex, sizeof(phex));
        render_color(phex, ANSI_BOLD, enable_color, phex_bold, sizeof(phex_bold));
        if (res->frame >= 0) {
            sb_appendf(&sb, "%s Translation verified -> Physical Address: %s (Frame %d)", tag, phex_bold, res->frame);
        } else {
            sb_appendf(&sb, "%s Translation verified -> Physical Address: %s", tag, phex_bold);
        }
    } else {
        char tag[32], fbold[64];
        FaultType ft = res->fault.type != FAULT_NONE ? res->fault.type : FAULT_OUT_OF_BOUNDS;
        const char *ftype = fault_type_str(ft);
        const char *msg = res->fault.message[0] ? res->fault.message : "Access denied by memory protection";
        if (ft == FAULT_PROTECTION_VIOLATION && res->access_type == ACCESS_WRITE) {
            msg = "write to read-only page";
        }
        render_color("[DENIED]", ANSI_RED, enable_color, tag, sizeof(tag));
        render_color(ftype, ANSI_BOLD, enable_color, fbold, sizeof(fbold));
        sb_appendf(&sb, "%s %s - %s", tag, fbold, msg);
    }

    if (os_action && os_action[0] != '\0') {
        sb_appendf(&sb, "\nOS action: %s", os_action);
    }
    return sb.data;
}

char *render_process_list(const SimSession *sess, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    if (enable_color) {
        sb_appendf(&sb, "%s%sPID   Name             State       Pages  Frames  Status%s",
                   ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    } else {
        sb_appendf(&sb, "PID   Name             State       Pages  Frames  Status");
    }

    for (int i = 0; i < sess->process_count; i++) {
        const Process *proc = &sess->processes[i];
        int frames_cnt = 0;
        for (int f = 0; f < sess->pm.frame_count; f++) {
            const PhysicalFrame *pf = pm_get_frame_const(&sess->pm, f);
            if (pf && pm_frame_has_pid(pf, proc->pid)) frames_cnt++;
        }

        char state_raw[16], state_col[64];
        snprintf(state_raw, sizeof(state_raw), "%-11s", process_state_str(proc->state));
        render_color(state_raw, proc_is_terminated(proc) ? ANSI_RED : ANSI_GREEN,
                     enable_color, state_col, sizeof(state_col));

        char role_col[32] = "";
        if (proc->is_kernel) render_color("(Kernel)", ANSI_DIM, enable_color, role_col, sizeof(role_col));

        sb_appendf(&sb, "\n%-5d %-16s %s %-6d %-7d %s",
                   proc->pid, proc->name, state_col, pt_size(&proc->page_table), frames_cnt, role_col);
    }
    return sb.data;
}

char *render_page_table(const Process *proc, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    sb_appendf(&sb, "Page table of PID %d (%s)\n", proc->pid, proc->name);
    if (enable_color) {
        sb_appendf(&sb, "%s%sVPN  Frame  V P  R W X  U  D Ref%s", ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    } else {
        sb_appendf(&sb, "VPN  Frame  V P  R W X  U  D Ref");
    }

    PageTableEntryView views[MAX_VPNS];
    int n = pt_get_all_entries(&proc->page_table, views, MAX_VPNS);
    if (n == 0) {
        sb_appendf(&sb, "\n (no entries)");
        return sb.data;
    }

    for (int i = 0; i < n; i++) {
        int vpn = views[i].vpn;
        const PageTableEntry *pte = views[i].pte;

        if (!pte->valid) {
            sb_appendf(&sb, "\n%2d     -    0 0  - - -  -  -  -", vpn);
            continue;
        }

        char frame_str[16];
        if (pte->frame >= 0) snprintf(frame_str, sizeof(frame_str), "%5d", pte->frame);
        else snprintf(frame_str, sizeof(frame_str), "    -");

        char perms_raw[16], perms_col[64];
        snprintf(perms_raw, sizeof(perms_raw), "%c %c %c",
                 pte->read ? 'r' : '-', pte->write ? 'w' : '-', pte->execute ? 'x' : '-');
        render_color(perms_raw, pte->write ? ANSI_GREEN : ANSI_YELLOW,
                     enable_color, perms_col, sizeof(perms_col));

        char extra[32] = "";
        if (pte->is_cow && pte->is_shared) snprintf(extra, sizeof(extra), " [COW] [SHM]");
        else if (pte->is_cow) snprintf(extra, sizeof(extra), " [COW]");
        else if (pte->is_shared) snprintf(extra, sizeof(extra), " [SHM]");

        char extra_col[64] = "";
        if (extra[0]) render_color(extra, ANSI_DIM, enable_color, extra_col, sizeof(extra_col));

        sb_appendf(&sb, "\n%2d %s    %d %d  %s  %c  %d  %d%s",
                   vpn, frame_str, pte->valid ? 1 : 0, pte->present ? 1 : 0,
                   perms_col, pte->user ? 'u' : 'k',
                   pte->dirty ? 1 : 0, pte->referenced ? 1 : 0, extra_col);
    }
    return sb.data;
}

char *render_segment_table(const Process *proc, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    sb_appendf(&sb, "Segment table of PID %d (%s) [Segmentation Mode]\n", proc->pid, proc->name);
    if (enable_color) {
        sb_appendf(&sb, "%s%sSegment   Base    Limit    R W X  Range%s", ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    } else {
        sb_appendf(&sb, "Segment   Base    Limit    R W X  Range");
    }

    if (proc->segment_count == 0) {
        sb_appendf(&sb, "\n (no segments defined)");
        return sb.data;
    }

    for (int i = 0; i < proc->segment_count; i++) {
        const SegmentDescriptor *seg = &proc->segments[i];
        char bhex[32], lhex[32], ehex[32];
        format_hex(seg->base, 4, bhex, sizeof(bhex));
        format_hex(seg->limit, 4, lhex, sizeof(lhex));
        format_hex((long long)seg->base + seg->limit - 1, 4, ehex, sizeof(ehex));
        sb_appendf(&sb, "\n%-8s  %s  %s    %c %c %c  %s - %s",
                   seg->name, bhex, lhex,
                   seg->read ? 'r' : '-', seg->write ? 'w' : '-', seg->execute ? 'x' : '-',
                   bhex, ehex);
    }
    return sb.data;
}

char *render_memory_map(const PhysicalMemory *pm, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    MemoryStats stats = pm_get_stats(pm);
    sb_appendf(&sb, "Physical memory (%d frames x %d B)  used: %d/%d (%g%%)\n",
               pm->frame_count, pm->page_size, stats.used_frames, stats.total_frames, stats.utilization_pct);

    StrBuf hdr, own;
    sb_init(&hdr);
    sb_init(&own);
    sb_appendf(&hdr, "Frame:");
    sb_appendf(&own, "Owner:");

    for (int i = 0; i < pm->frame_count; i++) {
        const PhysicalFrame *f = pm_get_frame_const(pm, i);
        sb_appendf(&hdr, " %02d", i);
        if (f->is_free) {
            sb_appendf(&own, "  -");
        } else if (f->is_kernel) {
            char kbuf[32];
            render_color("K", ANSI_BOLD, enable_color, kbuf, sizeof(kbuf));
            sb_appendf(&own, "  %s", kbuf);
        } else {
            sb_appendf(&own, " %2d", f->pid);
        }
    }

    sb_append_color(&sb, ANSI_DIM, hdr.data, enable_color);
    sb_appendf(&sb, "\n%s\n", own.data);
    sb_appendf(&sb, "Backing RAM allocated: %zu bytes (%d active frames)\n",
               stats.allocated_bytes, stats.used_frames);
    sb_append_color(&sb, ANSI_DIM, "Legend: K = kernel, number = PID, - = free", enable_color);

    free(hdr.data);
    free(own.data);
    return sb.data;
}

char *render_tlb(const TLB *tlb, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    TLBStats st = tlb_get_stats(tlb);
    char state_buf[32];
    render_color(tlb->enabled ? "ACTIVE" : "DISABLED",
                 tlb->enabled ? ANSI_GREEN : ANSI_YELLOW,
                 enable_color, state_buf, sizeof(state_buf));

    char title_buf[160];
    snprintf(title_buf, sizeof(title_buf), "TLB Cache (%s, size: %d) - %s",
             replace_policy_str(tlb->policy), tlb->size, state_buf);
    if (enable_color) sb_appendf(&sb, "%s%s%s%s\n", ANSI_BOLD, ANSI_CYAN, title_buf, ANSI_RESET);
    else sb_appendf(&sb, "%s\n", title_buf);

    sb_append_color(&sb, ANSI_BOLD, "Slot  PID  VPN    Frame  LastUsed/Inserted", enable_color);
    sb_appendf(&sb, "\n");

    if (st.entry_count == 0) {
        sb_appendf(&sb, " (TLB is empty)\n");
    } else {
        for (int i = 0; i < st.entry_count; i++) {
            const TLBEntry *e = &st.current_entries[i];
            if (tlb->policy == POLICY_FIFO) {
                sb_appendf(&sb, "%-5d %-4d %-6d %-6d Order: %lld\n", i, e->pid, e->vpn, e->frame, e->inserted_at);
            } else {
                sb_appendf(&sb, "%-5d %-4d %-6d %-6d Clock: %lld\n", i, e->pid, e->vpn, e->frame, e->last_used);
            }
        }
    }

    sb_appendf(&sb, "Lookups: %d   Hits: %d   Misses: %d   Hit Ratio: %g%%\n",
               st.total_lookups, st.hits, st.misses, st.hit_ratio);
    sb_appendf(&sb, "Effective Access Time (EAT): %g ns", st.effective_access_time);
    return sb.data;
}

char *render_stats(const FaultStats *f, const TLBStats *t, const MemoryStats *m, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    if (enable_color) sb_appendf(&sb, "%s%sFaults by type%s\n", ANSI_BOLD, ANSI_CYAN, ANSI_RESET);
    else sb_appendf(&sb, "Faults by type\n");

    static const FaultType order[6] = {
        FAULT_OUT_OF_BOUNDS,
        FAULT_INVALID_PAGE,
        FAULT_PAGE_FAULT,
        FAULT_PROTECTION_VIOLATION,
        FAULT_PRIVILEGE_VIOLATION,
        FAULT_SEGMENT_LIMIT
    };

    int max_fault = 1;
    for (int i = 0; i < 6; i++) {
        int c = f->fault_counts[(int)order[i]];
        if (c > max_fault) max_fault = c;
    }

    const int bar_width = 10;
    for (int i = 0; i < 6; i++) {
        int c = f->fault_counts[(int)order[i]];
        int filled = (int)llround(((double)c / (double)max_fault) * bar_width);
        if (filled < 0) filled = 0;
        if (filled > bar_width) filled = bar_width;

        char bar[64] = {0};
        size_t pos = 0;
        for (int b = 0; b < filled; b++) {
            memcpy(bar + pos, "█", 3);
            pos += 3;
        }
        for (int b = filled; b < bar_width; b++) {
            memcpy(bar + pos, "░", 3);
            pos += 3;
        }
        bar[pos] = '\0';

        char bar_col[96];
        render_color(bar, c > 0 ? ANSI_RED : ANSI_DIM, enable_color, bar_col, sizeof(bar_col));
        sb_appendf(&sb, " %-20s %s  %d\n", fault_type_str(order[i]), bar_col, c);
    }

    int pf_cnt = f->fault_counts[(int)FAULT_PAGE_FAULT];
    int denied = f->total_faults - pf_cnt;
    sb_appendf(&sb, "Total accesses: %d   Allowed: %d   Denied: %d   Page faults handled: %d\n",
               f->total_accesses, f->successful_accesses, denied, pf_cnt);
    sb_appendf(&sb, "TLB: hits=%d misses=%d hit ratio=%g%%   EAT=%gns\n",
               t->hits, t->misses, t->hit_ratio, t->effective_access_time);
    sb_appendf(&sb, "RAM Utilization: %d/%d frames (%g%%)   Terminated processes: %d",
               m->used_frames, m->total_frames, m->utilization_pct, f->terminated_processes);
    return sb.data;
}

char *render_log(const AccessLogEntry *logs, int total_logs, int count, bool enable_color) {
    StrBuf sb;
    sb_init(&sb);

    int shown = count < total_logs ? count : total_logs;
    if (shown < 0) shown = 0;
    char hdr[96];
    snprintf(hdr, sizeof(hdr), "=== Access History (Last %d entries) ===", shown);
    if (enable_color) sb_appendf(&sb, "%s%s%s%s", ANSI_BOLD, ANSI_CYAN, hdr, ANSI_RESET);
    else sb_appendf(&sb, "%s", hdr);

    if (!logs || total_logs == 0) {
        sb_appendf(&sb, "\n (no memory accesses recorded)");
        return sb.data;
    }

    for (int i = 0; i < shown; i++) {
        const AccessLogEntry *e = &logs[i];
        char verdict[32];
        render_color(e->success ? "[OK]    " : "[DENIED]",
                     e->success ? ANSI_GREEN : ANSI_RED,
                     enable_color, verdict, sizeof(verdict));
        char pid_buf[16];
        snprintf(pid_buf, sizeof(pid_buf), "PID %d", e->pid);
        sb_appendf(&sb, "\n#%d %s %-7s %-7s %-8s -> PA %s | %s",
                   e->id, verdict, pid_buf, e->access_label, e->vaddr_hex,
                   e->paddr_hex[0] ? e->paddr_hex : "N/A", e->explanation);
    }
    return sb.data;
}
