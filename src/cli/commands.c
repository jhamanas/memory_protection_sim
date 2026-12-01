#include "commands.h"
#include "parser.h"
#include "render.h"
#include "scenarios.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static char *fmt_alloc(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) return dup_str("");
    char *p = (char *)malloc((size_t)n + 1);
    if (!p) return NULL;
    va_start(ap, fmt);
    vsnprintf(p, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return p;
}

static char *color_alloc(const char *msg, const char *ansi_code, bool enable_color) {
    char *p = (char *)malloc(strlen(msg) + 32);
    if (!p) return NULL;
    render_color(msg, ansi_code, enable_color, p, strlen(msg) + 32);
    return p;
}

static bool equals_ci(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == *b;
}

static const CommandHelpEntry HELP_ENTRIES[] = {
    { "help",     "help [command]",                             "List all commands or view detailed usage of one", "" },
    { "config",   "config [set <param> <value>]",               "View or modify system hardware settings",
      "Parameters: frames <n>, pagesize <256|1024|4096>, mode <paging|segmentation>, tlb <on|off>, tlbsize <n>, replace <fifo|lru>, nx <on|off>" },
    { "reset",    "reset",                                      "Reinitialize RAM and subsystems to clean state", "" },
    { "create",   "create <name> <pages>",                      "Create a new process with the specified number of pages",
      "Allocates standard memory regions: Code (r-x), Data (rw-), Heap (rw-), Stack (rw-). Page 0 is reserved as unmapped null trap." },
    { "kill",     "kill <pid>",                                 "Forcibly terminate a process and reclaim its physical frames", "" },
    { "ps",       "ps",                                         "Display table of all processes, state, and frame usage", "" },
    { "fork",     "fork <pid>",                                 "Simulate fork() with Copy-On-Write",
      "Duplicates parent process page table, sharing physical frames as read-only. First write triggers a private copy." },
    { "protect",  "protect <pid> <page> <perms>",               "Change permission mask on a page table entry (e.g. protect 1 0 r--)",
      "Permissions must be a 3-character string: rwx, r-x, rw-, r--, or ---" },
    { "share",    "share <pidA> <pageA> <pidB> <pageB> <permsB>","Map Process A physical frame into Process B with specified permissions", "" },
    { "read",     "read <pid> <addr>",                          "Issue READ access (instruction fetch or data read)", "" },
    { "write",    "write <pid> <addr>",                         "Issue WRITE access (store or modify data)", "" },
    { "exec",     "exec <pid> <addr>",                          "Issue EXECUTE access (branch / execute instruction)", "" },
    { "access",   "access <pid> <addr> <r|w|x>",                "Generic memory access with specified type", "" },
    { "trace",    "trace <pid> <addr> <r|w|x>",                 "Detailed 9-stage hardware MMU translation step trace",
      "Displays an ASCII table showing every evaluation step: split, bounds, TLB, page table walk, present bit, privilege, permissions, and physical address computation." },
    { "pt",       "pt <pid>",                                   "Display page table of a process (VPN, Frame, V, P, Perms, D, Ref)", "" },
    { "seg",      "seg <pid>",                                  "Display segment table (Base, Limit, Perms) in Segmentation mode", "" },
    { "mem",      "mem",                                        "Display physical memory map (Frame table, owner PIDs, free frames)", "" },
    { "tlb",      "tlb [flush]",                                "Display TLB cache contents and hit/miss counts, or flush entries", "" },
    { "log",      "log [n | clear]",                            "View recent memory access audit log entries (default 10) or clear history", "" },
    { "stats",    "stats",                                      "Display system fault counts with ASCII bar chart, EAT, and RAM usage", "" },
    { "scenario", "scenario <list | run <number|name>>",        "List or execute one of the 7 attack/bug demonstration scenarios", "" },
    { "run",      "run <script_file.msim>",                     "Execute commands from a script file inside the current session", "" },
    { "export",   "export <log <file.csv> | stats <file.json>>","Save access history to CSV or performance statistics to JSON", "" },
    { "history",  "history",                                    "Show commands executed during this CLI session", "" },
    { "clear",    "clear",                                      "Clear the terminal screen", "" },
    { "exit",     "exit",                                       "Exit the simulator CLI", "" },
    { "quit",     "quit",                                       "Exit the simulator CLI", "" }
};

static const char *const VALID_COMMAND_NAMES[] = {
    "help", "config", "reset", "create", "kill", "ps", "fork", "protect", "share",
    "read", "write", "exec", "access", "trace", "pt", "seg", "mem", "tlb",
    "log", "stats", "scenario", "run", "export", "history", "clear", "exit", "quit"
};

const char *const *cmd_valid_names(int *out_count) {
    if (out_count) *out_count = (int)(sizeof(VALID_COMMAND_NAMES) / sizeof(VALID_COMMAND_NAMES[0]));
    return VALID_COMMAND_NAMES;
}

void cmd_outcome_free(CommandOutcome *out) {
    if (!out) return;
    free(out->text);
    free(out->json);
    out->text = NULL;
    out->json = NULL;
}

static bool fail_msg(CommandOutcome *out, bool color, int code, const char *err_msg) {
    out->ok = false;
    out->exit_code = code;
    snprintf(out->error, sizeof(out->error), "%s", err_msg);
    out->text = color_alloc(err_msg, "\x1b[31m", color);
    out->json = fmt_alloc("{\"ok\":false,\"error\":\"%s\"}", err_msg);
    return false;
}

static bool handle_generic_access(SimSession *sess, char args[][MAX_TOKEN_LEN], int argc, AccessType type, bool is_trace, CommandOutcome *out) {
    bool c = sess->config.color;
    if (argc < 2) {
        char usage[64];
        if (is_trace) snprintf(usage, sizeof(usage), "Usage: trace <pid> <addr> <r|w|x>");
        else {
            const char *v = type == ACCESS_READ ? "read" : (type == ACCESS_WRITE ? "write" : "exec");
            snprintf(usage, sizeof(usage), "Usage: %s <pid> <addr>", v);
        }
        return fail_msg(out, c, 0, usage);
    }

    int pid = 0;
    long long vaddr = 0;
    char err[MAX_MSG_LEN];
    if (!parse_positive_int(args[0], 0, INT32_MAX, &pid, err, sizeof(err))) {
        return fail_msg(out, c, 0, err);
    }
    if (!parse_address(args[1], &vaddr, NULL, err, sizeof(err))) {
        return fail_msg(out, c, 0, err);
    }

    TranslationResult res;
    AccessLogEntry log_entry;
    if (!sys_access(sess, pid, vaddr, type, &res, &log_entry, err, sizeof(err))) {
        char full_err[MAX_MSG_LEN];
        snprintf(full_err, sizeof(full_err), "[ACCESS ERROR] %s", err);
        out->ok = false;
        out->text = color_alloc(full_err, "\x1b[31m", c);
        snprintf(out->error, sizeof(out->error), "%s", err);
        return false;
    }

    const Process *proc = sys_find_process_const(sess, pid);
    const char *pname = proc ? proc->name : "process";

    out->ok = true;
    out->text = is_trace
        ? render_trace(&res, pname, log_entry.os_action, c)
        : render_access_short(&res, log_entry.os_action, c);

    const char *fname = (!res.success && res.fault.type != FAULT_NONE) ? fault_type_str(res.fault.type) : NULL;
    char pa_buf[32];
    if (res.physical_address >= 0) snprintf(pa_buf, sizeof(pa_buf), "%lld", res.physical_address);
    else snprintf(pa_buf, sizeof(pa_buf), "null");

    out->json = fmt_alloc(
        "{\"ok\":%s,\"fault\":%s%s%s,\"pid\":%d,\"vaddr\":%lld,\"access\":\"%s\",\"physicalAddress\":%s,\"tlbHit\":%s}",
        res.success ? "true" : "false",
        fname ? "\"" : "", fname ? fname : "null", fname ? "\"" : "",
        pid, vaddr, access_type_str(type), pa_buf,
        res.tlb_hit ? "true" : "false"
    );
    return true;
}

static bool handle_scenario_run(SimSession *sess, const ScenarioDef *sc, CommandOutcome *out) {
    bool c = sess->config.color;
    ScenarioStep steps[MAX_SCENARIO_STEPS];
    int step_count = 0;
    sc->prepare(sess, steps, &step_count);

    size_t cap = 4096;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return fail_msg(out, c, 2, "Out of memory");
    buf[0] = '\0';

    #define APPEND_STR(str) do { \
        const char *_s = (str); \
        size_t _n = strlen(_s); \
        if (len + _n + 2 > cap) { \
            while (len + _n + 2 > cap) cap *= 2; \
            char *_np = (char *)realloc(buf, cap); \
            if (_np) buf = _np; \
        } \
        memcpy(buf + len, _s, _n); \
        len += _n; \
        buf[len] = '\0'; \
    } while (0)

    char hdr[192];
    snprintf(hdr, sizeof(hdr), "\n=== SCENARIO: %s ===", sc->title);
    char *hdr_col = color_alloc(hdr, c ? "\x1b[1m\x1b[36m" : "", c);
    APPEND_STR(hdr_col); free(hdr_col); APPEND_STR("\n");

    char meta[512];
    snprintf(meta, sizeof(meta), "Category:    %s\nDescription: %s\n\n",
             sc->tag, sc->description);
    APPEND_STR(meta);

    for (int i = 0; i < step_count; i++) {
        char st_line[384];
        snprintf(st_line, sizeof(st_line), "[Step %d/%d] %s", i + 1, step_count, steps[i].narration);
        char *st_col = color_alloc(st_line, c ? "\x1b[1m\x1b[33m" : "", c);
        APPEND_STR(st_col); free(st_col); APPEND_STR("\n");

        TranslationResult res;
        AccessLogEntry log_entry;
        char err[MAX_MSG_LEN];
        if (sys_access(sess, steps[i].pid, steps[i].virtual_address, steps[i].access_type, &res, &log_entry, err, sizeof(err))) {
            char *short_str = render_access_short(&res, log_entry.os_action, c);
            APPEND_STR("  -> Access: ");
            APPEND_STR(short_str);
            APPEND_STR("\n");
            free(short_str);
        }
    }

    char *done_col = color_alloc("✔ Scenario completed. Check 'log' or 'stats' for full audit report.", c ? "\x1b[1m\x1b[32m" : "", c);
    APPEND_STR("\n"); APPEND_STR(done_col); free(done_col); APPEND_STR("\n");

    char exp_line[1024];
    snprintf(exp_line, sizeof(exp_line), "Explanation: %s", sc->explanation);
    char *exp_col = color_alloc(exp_line, "\x1b[2m", c);
    APPEND_STR(exp_col); free(exp_col);

    #undef APPEND_STR

    out->ok = true;
    out->text = buf;
    out->json = fmt_alloc("{\"ok\":true,\"scenario\":\"%s\",\"title\":\"%s\"}", sc->id, sc->title);
    return true;
}

bool dispatch_command(SimSession *sess, const char *line, CommandOutcome *out) {
    if (!sess || !out) return false;
    memset(out, 0, sizeof(*out));
    if (!line) {
        out->ok = true;
        out->text = dup_str("");
        return true;
    }

    char tokens[MAX_TOKENS][MAX_TOKEN_LEN];
    int ntok = tokenize(line, tokens, MAX_TOKENS);
    if (ntok == 0) {
        out->ok = true;
        out->text = dup_str("");
        return true;
    }

    /* Record trimmed input into history */
    if (sess->history_count < MAX_HISTORY) {
        const char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        snprintf(sess->history[sess->history_count], sizeof(sess->history[0]), "%s", p);
        size_t hl = strlen(sess->history[sess->history_count]);
        while (hl > 0 && isspace((unsigned char)sess->history[sess->history_count][hl - 1])) {
            sess->history[sess->history_count][--hl] = '\0';
        }
        sess->history_count++;
    }

    char cmd[MAX_TOKEN_LEN];
    size_t ci = 0;
    for (; tokens[0][ci] && ci + 1 < sizeof(cmd); ci++) {
        cmd[ci] = (char)tolower((unsigned char)tokens[0][ci]);
    }
    cmd[ci] = '\0';

    char (*args)[MAX_TOKEN_LEN] = &tokens[1];
    int argc = ntok - 1;
    bool c = sess->config.color;

    if (strcmp(cmd, "help") == 0) {
        out->ok = true;
        int hc = (int)(sizeof(HELP_ENTRIES) / sizeof(HELP_ENTRIES[0]));
        out->text = render_help(HELP_ENTRIES, hc, argc > 0 ? args[0] : NULL, c);
        out->json = fmt_alloc("{\"command\":\"help\"}");
        return true;
    }

    if (strcmp(cmd, "config") == 0) {
        if (argc == 0) {
            out->ok = true;
            out->text = render_config(&sess->config, c);
            out->json = fmt_alloc(
                "{\"mode\":\"%s\",\"pageSize\":%d,\"frames\":%d,\"tlb\":%s,\"nx\":%s}",
                sim_mode_str(sess->config.mode), sess->config.page_size, sess->config.frames,
                sess->config.tlb ? "true" : "false", sess->config.nx ? "true" : "false"
            );
            return true;
        }
        if (equals_ci(args[0], "set")) {
            if (argc < 3) return fail_msg(out, c, 0, "Usage: config set <param> <value>");
            char msg[MAX_MSG_LEN];
            if (sys_config_set(sess, args[1], args[2], msg, sizeof(msg))) {
                char full[MAX_MSG_LEN + 16];
                snprintf(full, sizeof(full), "[OK] %s", msg);
                out->ok = true;
                out->text = color_alloc(full, "\x1b[32m", c);
                out->json = fmt_alloc("{\"ok\":true,\"param\":\"%s\",\"value\":\"%s\"}", args[1], args[2]);
                return true;
            }
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[CONFIG ERROR] %s", msg);
            return fail_msg(out, c, 0, full);
        }
        return fail_msg(out, c, 0, "Invalid config command. Usage: config or config set <param> <value>");
    }

    if (strcmp(cmd, "reset") == 0) {
        char msg[MAX_MSG_LEN];
        sys_reset(sess, msg, sizeof(msg));
        char full[MAX_MSG_LEN + 16];
        snprintf(full, sizeof(full), "[OK] %s", msg);
        out->ok = true;
        out->text = color_alloc(full, "\x1b[32m", c);
        out->json = dup_str("{\"ok\":true,\"action\":\"reset\"}");
        return true;
    }

    if (strcmp(cmd, "create") == 0) {
        if (argc < 2) return fail_msg(out, c, 0, "Usage: create <name> <pages>");
        int pages = 0;
        char err[MAX_MSG_LEN];
        if (!parse_positive_int(args[1], 1, MAX_CREATE_PAGES, &pages, err, sizeof(err))) {
            char full[MAX_MSG_LEN + 32];
            snprintf(full, sizeof(full), "Invalid page count: %s", err);
            return fail_msg(out, c, 0, full);
        }
        int pid = 0;
        if (!sys_create_process(sess, args[0], pages, &pid, err, sizeof(err))) {
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[CREATE FAILED] %s", err);
            return fail_msg(out, c, 0, full);
        }
        char ok_tag[32];
        render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
        out->ok = true;
        out->text = fmt_alloc("%s Created process '%s' with PID %d (%d virtual pages allocated).",
                              ok_tag, args[0], pid, pages);
        out->json = fmt_alloc("{\"ok\":true,\"pid\":%d,\"name\":\"%s\",\"pages\":%d}", pid, args[0], pages);
        return true;
    }

    if (strcmp(cmd, "kill") == 0) {
        if (argc < 1) return fail_msg(out, c, 0, "Usage: kill <pid>");
        int pid = 0;
        char err[MAX_MSG_LEN];
        if (!parse_positive_int(args[0], 0, INT32_MAX, &pid, err, sizeof(err))) {
            return fail_msg(out, c, 0, err);
        }
        int freed[MAX_FRAMES], freed_cnt = 0;
        char pname[MAX_NAME_LEN];
        if (!sys_kill(sess, pid, freed, MAX_FRAMES, &freed_cnt, pname, sizeof(pname), err, sizeof(err))) {
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[KILL FAILED] %s", err);
            return fail_msg(out, c, 0, full);
        }
        char list_buf[256] = {0};
        if (freed_cnt == 0) {
            snprintf(list_buf, sizeof(list_buf), "none");
        } else {
            size_t pos = 0;
            for (int i = 0; i < freed_cnt && pos + 8 < sizeof(list_buf); i++) {
                int w = snprintf(list_buf + pos, sizeof(list_buf) - pos, "%s%d", i > 0 ? ", " : "", freed[i]);
                if (w > 0) pos += (size_t)w;
            }
        }
        char ok_tag[32];
        render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
        out->ok = true;
        out->text = fmt_alloc("%s Terminated process %s (PID %d). Reclaimed frames: [%s].",
                              ok_tag, pname, pid, list_buf);
        out->json = fmt_alloc("{\"ok\":true,\"pid\":%d,\"freedCount\":%d}", pid, freed_cnt);
        return true;
    }

    if (strcmp(cmd, "ps") == 0) {
        out->ok = true;
        out->text = render_process_list(sess, c);
        out->json = fmt_alloc("{\"ok\":true,\"processCount\":%d}", sess->process_count);
        return true;
    }

    if (strcmp(cmd, "fork") == 0) {
        if (argc < 1) return fail_msg(out, c, 0, "Usage: fork <pid>");
        int pid = 0;
        char err[MAX_MSG_LEN];
        if (!parse_positive_int(args[0], 1, INT32_MAX, &pid, err, sizeof(err))) {
            return fail_msg(out, c, 0, err);
        }
        int child_pid = 0;
        char child_name[MAX_NAME_LEN];
        if (!sys_fork(sess, pid, &child_pid, child_name, sizeof(child_name), err, sizeof(err))) {
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[FORK FAILED] %s", err);
            return fail_msg(out, c, 0, full);
        }
        char ok_tag[32];
        render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
        out->ok = true;
        out->text = fmt_alloc("%s Forked PID %d -> Created Child PID %d ('%s') with Copy-On-Write. Shared pages set to read-only.",
                              ok_tag, pid, child_pid, child_name);
        out->json = fmt_alloc("{\"ok\":true,\"parentPid\":%d,\"childPid\":%d}", pid, child_pid);
        return true;
    }

    if (strcmp(cmd, "protect") == 0) {
        if (argc < 3) return fail_msg(out, c, 0, "Usage: protect <pid> <page> <perms>");
        int pid = 0, page = 0;
        Permissions perms;
        char mask[8], err[MAX_MSG_LEN];
        if (!parse_positive_int(args[0], 0, INT32_MAX, &pid, err, sizeof(err))) return fail_msg(out, c, 0, err);
        if (!parse_positive_int(args[1], 0, MAX_VPNS - 1, &page, err, sizeof(err))) return fail_msg(out, c, 0, err);
        if (!parse_permissions(args[2], &perms, mask, sizeof(mask), err, sizeof(err))) return fail_msg(out, c, 0, err);

        char msg[MAX_MSG_LEN];
        if (!sys_mprotect(sess, pid, page, &perms, msg, sizeof(msg))) {
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[PROTECT FAILED] %s", msg);
            return fail_msg(out, c, 0, full);
        }
        char ok_tag[32];
        render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
        out->ok = true;
        out->text = fmt_alloc("%s %s", ok_tag, msg);
        out->json = fmt_alloc("{\"ok\":true,\"pid\":%d,\"page\":%d,\"perms\":\"%s\"}", pid, page, mask);
        return true;
    }

    if (strcmp(cmd, "share") == 0) {
        if (argc < 5) return fail_msg(out, c, 0, "Usage: share <pidA> <pageA> <pidB> <pageB> <permsB>");
        int pid_a = 0, page_a = 0, pid_b = 0, page_b = 0;
        Permissions perms_b;
        char mask[8], err[MAX_MSG_LEN];
        if (!parse_positive_int(args[0], 0, INT32_MAX, &pid_a, err, sizeof(err)) ||
            !parse_positive_int(args[1], 0, MAX_VPNS - 1, &page_a, err, sizeof(err)) ||
            !parse_positive_int(args[2], 0, INT32_MAX, &pid_b, err, sizeof(err)) ||
            !parse_positive_int(args[3], 0, MAX_VPNS - 1, &page_b, err, sizeof(err)) ||
            !parse_permissions(args[4], &perms_b, mask, sizeof(mask), err, sizeof(err))) {
            return fail_msg(out, c, 0, "Invalid share arguments. Check PIDs, page numbers, and permission string.");
        }
        char msg[MAX_MSG_LEN];
        if (!sys_shm_map(sess, pid_a, page_a, pid_b, page_b, &perms_b, msg, sizeof(msg))) {
            char full[MAX_MSG_LEN + 24];
            snprintf(full, sizeof(full), "[SHARE FAILED] %s", msg);
            return fail_msg(out, c, 0, full);
        }
        char ok_tag[32];
        render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
        out->ok = true;
        out->text = fmt_alloc("%s %s", ok_tag, msg);
        out->json = fmt_alloc("{\"ok\":true,\"pidA\":%d,\"pageA\":%d,\"pidB\":%d,\"pageB\":%d,\"permsB\":\"%s\"}",
                              pid_a, page_a, pid_b, page_b, mask);
        return true;
    }

    if (strcmp(cmd, "read") == 0)  return handle_generic_access(sess, args, argc, ACCESS_READ, false, out);
    if (strcmp(cmd, "write") == 0) return handle_generic_access(sess, args, argc, ACCESS_WRITE, false, out);
    if (strcmp(cmd, "exec") == 0)  return handle_generic_access(sess, args, argc, ACCESS_EXECUTE, false, out);

    if (strcmp(cmd, "access") == 0) {
        if (argc < 3) return fail_msg(out, c, 0, "Usage: access <pid> <addr> <r|w|x>");
        AccessType type;
        if (!parse_access_type(args[2], &type)) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Invalid access type '%s'. Use 'r', 'w', or 'x'.", args[2]);
            return fail_msg(out, c, 0, msg);
        }
        return handle_generic_access(sess, args, 2, type, false, out);
    }

    if (strcmp(cmd, "trace") == 0) {
        if (argc < 3) return fail_msg(out, c, 0, "Usage: trace <pid> <addr> <r|w|x>");
        AccessType type;
        if (!parse_access_type(args[2], &type)) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Invalid access type '%s'. Use 'r', 'w', or 'x'.", args[2]);
            return fail_msg(out, c, 0, msg);
        }
        return handle_generic_access(sess, args, 2, type, true, out);
    }

    if (strcmp(cmd, "pt") == 0 || strcmp(cmd, "seg") == 0) {
        if (argc < 1) {
            char msg[32];
            snprintf(msg, sizeof(msg), "Usage: %s <pid>", cmd);
            return fail_msg(out, c, 0, msg);
        }
        int pid = 0;
        char err[MAX_MSG_LEN];
        if (!parse_positive_int(args[0], 0, INT32_MAX, &pid, err, sizeof(err))) {
            return fail_msg(out, c, 0, err);
        }
        const Process *proc = sys_find_process_const(sess, pid);
        if (!proc) {
            char msg[64];
            snprintf(msg, sizeof(msg), "Process %d not found.", pid);
            return fail_msg(out, c, 0, msg);
        }
        out->ok = true;
        out->text = (strcmp(cmd, "pt") == 0) ? render_page_table(proc, c) : render_segment_table(proc, c);
        out->json = fmt_alloc("{\"ok\":true,\"pid\":%d}", pid);
        return true;
    }

    if (strcmp(cmd, "mem") == 0) {
        MemoryStats ms = pm_get_stats(&sess->pm);
        out->ok = true;
        out->text = render_memory_map(&sess->pm, c);
        out->json = fmt_alloc("{\"totalFrames\":%d,\"usedFrames\":%d,\"freeFrames\":%d,\"utilizationPct\":%.1f}",
                              ms.total_frames, ms.used_frames, ms.free_frames, ms.utilization_pct);
        return true;
    }

    if (strcmp(cmd, "tlb") == 0) {
        if (argc > 0 && equals_ci(args[0], "flush")) {
            sys_tlb_flush(sess);
            char ok_tag[32];
            render_color("[OK]", "\x1b[32m", c, ok_tag, sizeof(ok_tag));
            out->ok = true;
            out->text = fmt_alloc("%s TLB flushed. All associative slots cleared.", ok_tag);
            out->json = dup_str("{\"ok\":true,\"action\":\"tlb_flush\"}");
            return true;
        }
        TLBStats ts = tlb_get_stats(&sess->tlb);
        out->ok = true;
        out->text = render_tlb(&sess->tlb, c);
        out->json = fmt_alloc("{\"hits\":%d,\"misses\":%d,\"hitRatio\":%.1f,\"effectiveAccessTime\":%.2f}",
                              ts.hits, ts.misses, ts.hit_ratio, ts.effective_access_time);
        return true;
    }

    if (strcmp(cmd, "log") == 0) {
        if (argc > 0 && equals_ci(args[0], "clear")) {
            fh_reset(&sess->fh);
            out->ok = true;
            out->text = color_alloc("[OK] Access log history cleared.", "\x1b[32m", c);
            out->json = dup_str("{\"ok\":true,\"action\":\"log_clear\"}");
            return true;
        }
        int cnt = 10;
        if (argc > 0) {
            int parsed = atoi(args[0]);
            if (parsed > 0) cnt = parsed;
        }
        out->ok = true;
        out->text = render_log(sess->fh.logs, sess->fh.log_count, cnt, c);
        out->json = fmt_alloc("{\"ok\":true,\"count\":%d}", sess->fh.log_count);
        return true;
    }

    if (strcmp(cmd, "stats") == 0) {
        FaultStats fs = fh_get_stats(&sess->fh);
        TLBStats ts = tlb_get_stats(&sess->tlb);
        MemoryStats ms = pm_get_stats(&sess->pm);
        out->ok = true;
        out->text = render_stats(&fs, &ts, &ms, c);
        out->json = fmt_alloc("{\"totalAccesses\":%d,\"successfulAccesses\":%d,\"totalFaults\":%d,\"terminatedProcesses\":%d}",
                              fs.total_accesses, fs.successful_accesses, fs.total_faults, fs.terminated_processes);
        return true;
    }

    if (strcmp(cmd, "scenario") == 0) {
        if (argc == 0 || equals_ci(args[0], "list")) {
            int sc_count = 0;
            const ScenarioDef *all = scenarios_all(&sc_count);
            size_t cap = 2048, len = 0;
            char *buf = (char *)malloc(cap);
            buf[0] = '\0';
            char *hdr = color_alloc("=== Attack & Bug Demonstration Scenarios ===", c ? "\x1b[1m\x1b[36m" : "", c);
            len += (size_t)snprintf(buf + len, cap - len, "%s\n", hdr);
            free(hdr);
            for (int i = 0; i < sc_count; i++) {
                char num_s[8], cmd_s[32];
                snprintf(num_s, sizeof(num_s), "%d.", i + 1);
                snprintf(cmd_s, sizeof(cmd_s), "scenario run %d", i + 1);
                char *num_c = color_alloc(num_s, "\x1b[1m", c);
                char *tit_c = color_alloc(all[i].title, "\x1b[1m", c);
                char *cmd_c = color_alloc(cmd_s, "\x1b[36m", c);
                len += (size_t)snprintf(buf + len, cap - len, "  %s %s\n     Concept: %s\n     Command: %s%s",
                                        num_c, tit_c, all[i].concept, cmd_c, i + 1 < sc_count ? "\n" : "");
                free(num_c); free(tit_c); free(cmd_c);
            }
            out->ok = true;
            out->text = buf;
            out->json = dup_str("{\"ok\":true,\"scenarios\":7}");
            return true;
        }
        if (equals_ci(args[0], "run")) {
            if (argc < 2) return fail_msg(out, c, 0, "Usage: scenario run <number|name>");
            const ScenarioDef *sc = scenario_find(args[1]);
            if (!sc) {
                char msg[128];
                snprintf(msg, sizeof(msg), "Unknown scenario '%s'. Type 'scenario list'.", args[1]);
                return fail_msg(out, c, 0, msg);
            }
            return handle_scenario_run(sess, sc, out);
        }
        return fail_msg(out, c, 0, "Usage: scenario list OR scenario run <number|name>");
    }

    if (strcmp(cmd, "run") == 0) {
        if (argc < 1) return fail_msg(out, c, 0, "Usage: run <file.msim>");
        FILE *fp = fopen(args[0], "r");
        if (!fp) {
            char msg[MAX_MSG_LEN];
            snprintf(msg, sizeof(msg), "Script file not found: %s", args[0]);
            return fail_msg(out, c, 3, msg);
        }

        size_t cap = 4096, len = 0;
        char *buf = (char *)malloc(cap);
        buf[0] = '\0';

        #define RUN_APPEND(s) do { \
            const char *_ss = (s); \
            size_t _nn = strlen(_ss); \
            if (len + _nn + 4 > cap) { \
                while (len + _nn + 4 > cap) cap *= 2; \
                char *_np = (char *)realloc(buf, cap); \
                if (_np) buf = _np; \
            } \
            memcpy(buf + len, _ss, _nn); \
            len += _nn; \
            buf[len] = '\0'; \
        } while (0)

        char start_tag[300];
        snprintf(start_tag, sizeof(start_tag), "[EXECUTING SCRIPT: %s]", args[0]);
        char *start_col = color_alloc(start_tag, "\x1b[36m", c);
        RUN_APPEND(start_col); free(start_col); RUN_APPEND("\n");

        char line_buf[1024];
        int line_num = 0;
        while (fgets(line_buf, sizeof(line_buf), fp) != NULL) {
            line_num++;
            char *p = line_buf;
            while (*p && isspace((unsigned char)*p)) p++;
            size_t plen = strlen(p);
            while (plen > 0 && isspace((unsigned char)p[plen - 1])) p[--plen] = '\0';
            if (plen == 0 || p[0] == '#') continue;

            char echo[1040];
            snprintf(echo, sizeof(echo), "> %s", p);
            char *echo_col = color_alloc(echo, "\x1b[1m", c);
            RUN_APPEND(echo_col); free(echo_col); RUN_APPEND("\n");

            CommandOutcome sub;
            dispatch_command(sess, p, &sub);
            if (sub.text && sub.text[0] != '\0') {
                RUN_APPEND(sub.text);
                RUN_APPEND("\n");
            }
            if (!sub.ok && sub.exit_code == 2) {
                char err_line[128];
                snprintf(err_line, sizeof(err_line), "[SCRIPT ERROR at line %d]: Execution stopped.", line_num);
                char *err_col = color_alloc(err_line, "\x1b[31m", c);
                RUN_APPEND(err_col); free(err_col);
                snprintf(out->error, sizeof(out->error), "%s", sub.error);
                cmd_outcome_free(&sub);
                fclose(fp);
                out->ok = false;
                out->exit_code = 2;
                out->text = buf;
                return false;
            }
            cmd_outcome_free(&sub);
        }
        fclose(fp);

        char *done_col = color_alloc("[SCRIPT COMPLETED]", "\x1b[32m", c);
        RUN_APPEND(done_col); free(done_col);
        #undef RUN_APPEND

        out->ok = true;
        out->text = buf;
        out->json = fmt_alloc("{\"ok\":true,\"script\":\"%s\"}", args[0]);
        return true;
    }

    if (strcmp(cmd, "export") == 0) {
        if (argc < 2) return fail_msg(out, c, 0, "Usage: export log <file.csv> OR export stats <file.json>");
        char err[MAX_MSG_LEN];
        if (equals_ci(args[0], "log")) {
            int cnt = 0;
            if (!sys_export_log_csv(sess, args[1], &cnt, err, sizeof(err))) {
                return fail_msg(out, c, 0, err);
            }
            char msg[320];
            snprintf(msg, sizeof(msg), "[OK] Exported %d access log entries to '%s'.", cnt, args[1]);
            out->ok = true;
            out->text = color_alloc(msg, "\x1b[32m", c);
            out->json = fmt_alloc("{\"ok\":true,\"count\":%d,\"filePath\":\"%s\"}", cnt, args[1]);
            return true;
        }
        if (equals_ci(args[0], "stats")) {
            if (!sys_export_stats_json(sess, args[1], err, sizeof(err))) {
                return fail_msg(out, c, 0, err);
            }
            char msg[320];
            snprintf(msg, sizeof(msg), "[OK] Exported system statistics to '%s'.", args[1]);
            out->ok = true;
            out->text = color_alloc(msg, "\x1b[32m", c);
            out->json = fmt_alloc("{\"ok\":true,\"filePath\":\"%s\"}", args[1]);
            return true;
        }
        char msg[128];
        snprintf(msg, sizeof(msg), "Invalid export target '%s'. Use 'log' or 'stats'.", args[0]);
        return fail_msg(out, c, 0, msg);
    }

    if (strcmp(cmd, "history") == 0) {
        out->ok = true;
        if (sess->history_count == 0) {
            out->text = dup_str(" (command history is empty)");
            out->json = dup_str("[]");
            return true;
        }
        size_t cap = 1024, len = 0;
        char *buf = (char *)malloc(cap);
        buf[0] = '\0';
        for (int i = 0; i < sess->history_count; i++) {
            char row[300];
            int w = snprintf(row, sizeof(row), "%s  %3d  %s", i > 0 ? "\n" : "", i + 1, sess->history[i]);
            if (len + (size_t)w + 1 > cap) {
                cap *= 2;
                char *np = (char *)realloc(buf, cap);
                if (np) buf = np;
            }
            memcpy(buf + len, row, (size_t)w + 1);
            len += (size_t)w;
        }
        out->text = buf;
        out->json = fmt_alloc("{\"count\":%d}", sess->history_count);
        return true;
    }

    if (strcmp(cmd, "clear") == 0) {
        printf("\x1b[2J\x1b[0;0H");
        fflush(stdout);
        out->ok = true;
        out->text = dup_str("");
        out->json = dup_str("{\"ok\":true}");
        return true;
    }

    if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
        out->ok = true;
        out->should_exit = true;
        out->text = dup_str("Exiting Memory Protection Simulator. Goodbye!");
        out->json = dup_str("{\"ok\":true,\"exit\":true}");
        return true;
    }

    int vc_count = 0;
    const char *const *valid_cmds = cmd_valid_names(&vc_count);
    const char *suggestion = find_closest_command(cmd, valid_cmds, vc_count, 2);
    char msg[320];
    if (suggestion) {
        snprintf(msg, sizeof(msg), "Unknown command '%s'. Type 'help'. Did you mean '%s'?", cmd, suggestion);
    } else {
        snprintf(msg, sizeof(msg), "Unknown command '%s'. Type 'help'.", cmd);
    }
    return fail_msg(out, c, 2, msg);
}
