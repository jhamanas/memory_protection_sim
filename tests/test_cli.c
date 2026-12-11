#include "commands.h"
#include "parser.h"
#include "render.h"
#include "syscalls.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_total = 0;
static int g_passed = 0;

#define RUN_TEST(fn) do { \
    g_total++; \
    fn(); \
    g_passed++; \
    printf("  ✓ %s\n", #fn); \
} while (0)

static void test_tokenize(void) {
    char toks[MAX_TOKENS][MAX_TOKEN_LEN];

    assert(tokenize("create editor 4", toks, MAX_TOKENS) == 3);
    assert(strcmp(toks[0], "create") == 0 && strcmp(toks[1], "editor") == 0 && strcmp(toks[2], "4") == 0);

    assert(tokenize("  read   1   0x1000  ", toks, MAX_TOKENS) == 3);
    assert(strcmp(toks[2], "0x1000") == 0);

    assert(tokenize("create \"My Web Browser\" 4", toks, MAX_TOKENS) == 3);
    assert(strcmp(toks[1], "My Web Browser") == 0);

    assert(tokenize("create 'Text Editor' 4", toks, MAX_TOKENS) == 3);
    assert(strcmp(toks[1], "Text Editor") == 0);

    assert(tokenize("", toks, MAX_TOKENS) == 0);
    assert(tokenize("   ", toks, MAX_TOKENS) == 0);
}

static void test_parse_address(void) {
    long long v = 0;
    bool is_hex = false;
    char err[MAX_MSG_LEN];

    assert(parse_address("0x1000", &v, &is_hex, err, sizeof(err)) && v == 4096 && is_hex);
    assert(parse_address("0x1A2B", &v, &is_hex, err, sizeof(err)) && v == 6699 && is_hex);
    assert(parse_address("0X400", &v, &is_hex, err, sizeof(err)) && v == 1024 && is_hex);
    assert(parse_address("0x0", &v, &is_hex, err, sizeof(err)) && v == 0 && is_hex);

    assert(parse_address("6699", &v, &is_hex, err, sizeof(err)) && v == 6699 && !is_hex);
    assert(parse_address("0", &v, &is_hex, err, sizeof(err)) && v == 0 && !is_hex);
    assert(parse_address("4096", &v, &is_hex, err, sizeof(err)) && v == 4096 && !is_hex);

    assert(!parse_address("0xZZZ", &v, &is_hex, err, sizeof(err)));
    assert(!parse_address("-10", &v, &is_hex, err, sizeof(err)));
    assert(!parse_address("hello", &v, &is_hex, err, sizeof(err)));
    assert(!parse_address("", &v, &is_hex, err, sizeof(err)));
}

static void test_parse_permissions(void) {
    Permissions p;
    char mask[8], err[MAX_MSG_LEN];

    assert(parse_permissions("rwx", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(p.read && p.write && p.execute && strcmp(mask, "rwx") == 0);

    assert(parse_permissions("r-x", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(p.read && !p.write && p.execute && strcmp(mask, "r-x") == 0);

    assert(parse_permissions("rw-", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(p.read && p.write && !p.execute && strcmp(mask, "rw-") == 0);

    assert(parse_permissions("RWX", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(strcmp(mask, "rwx") == 0);

    assert(!parse_permissions("rx", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(!parse_permissions("rwxr", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(!parse_permissions("abc", &p, mask, sizeof(mask), err, sizeof(err)));
    assert(!parse_permissions("", &p, mask, sizeof(mask), err, sizeof(err)));
}

static void test_parse_access_type(void) {
    AccessType t;
    assert(parse_access_type("r", &t) && t == ACCESS_READ);
    assert(parse_access_type("READ", &t) && t == ACCESS_READ);
    assert(parse_access_type("w", &t) && t == ACCESS_WRITE);
    assert(parse_access_type("write", &t) && t == ACCESS_WRITE);
    assert(parse_access_type("x", &t) && t == ACCESS_EXECUTE);
    assert(parse_access_type("exec", &t) && t == ACCESS_EXECUTE);
    assert(parse_access_type("execute", &t) && t == ACCESS_EXECUTE);
    assert(!parse_access_type("invalid", &t));
    assert(!parse_access_type("", &t));
}

static void test_parse_positive_int(void) {
    int v = 0;
    char err[MAX_MSG_LEN];
    assert(parse_positive_int("5", 0, 100, &v, err, sizeof(err)) && v == 5);
    assert(parse_positive_int("0", 0, 100, &v, err, sizeof(err)) && v == 0);
    assert(parse_positive_int("16", 1, 64, &v, err, sizeof(err)) && v == 16);

    assert(!parse_positive_int("0", 1, 64, &v, err, sizeof(err)));
    assert(!parse_positive_int("100", 1, 64, &v, err, sizeof(err)));
    assert(!parse_positive_int("-4", 0, 64, &v, err, sizeof(err)));
    assert(!parse_positive_int("abc", 0, 64, &v, err, sizeof(err)));
}

static void test_levenshtein_and_suggestions(void) {
    assert(levenshtein_distance("confit", "config") == 1);
    assert(levenshtein_distance("hel", "help") == 1);
    assert(levenshtein_distance("trace", "tract") == 1);
    assert(levenshtein_distance("create", "crate") == 1);

    const char *cmds[] = { "help", "config", "reset", "create", "kill", "ps", "read", "write", "trace" };
    assert(strcmp(find_closest_command("confit", cmds, 9, 2), "config") == 0);
    assert(strcmp(find_closest_command("crate", cmds, 9, 2), "create") == 0);
    assert(strcmp(find_closest_command("hlp", cmds, 9, 2), "help") == 0);
    assert(find_closest_command("zzzzzz", cmds, 9, 2) == NULL);
}

static void test_strip_ansi_and_pad_visible(void) {
    char stripped[128];
    strip_ansi("\x1b[32m[OK]\x1b[0m \x1b[1mText\x1b[0m", stripped, sizeof(stripped));
    assert(strcmp(stripped, "[OK] Text") == 0);

    char pad_col[128], pad_plain[128], pad_col_stripped[128];
    pad_visible("\x1b[32m[OK]\x1b[0m", 10, PAD_LEFT, pad_col, sizeof(pad_col));
    pad_visible("[OK]", 10, PAD_LEFT, pad_plain, sizeof(pad_plain));
    strip_ansi(pad_col, pad_col_stripped, sizeof(pad_col_stripped));
    assert(strlen(pad_col_stripped) == 10);
    assert(strcmp(pad_col_stripped, pad_plain) == 0);
}

static void test_render_config_and_trace_and_stats(void) {
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    char *cfg_out = render_config(&cfg, false);
    assert(strstr(cfg_out, "Mode:             PAGING") != NULL);
    assert(strstr(cfg_out, "Page Size:        4096 bytes") != NULL);
    assert(strstr(cfg_out, "Physical Frames:  16") != NULL);
    assert(strstr(cfg_out, "TLB Cache:        ENABLED") != NULL);
    assert(strstr(cfg_out, "NX Bit (No-Exec): ENFORCED") != NULL);
    free(cfg_out);

    TranslationResult tr;
    memset(&tr, 0, sizeof(tr));
    tr.pid = 1;
    tr.access_type = ACCESS_WRITE;
    tr.virtual_address = 0x2004;
    tr.physical_address = -1;
    tr.page_size = 4096;
    tr.success = false;
    tr.fault.type = FAULT_PROTECTION_VIOLATION;
    snprintf(tr.fault.message, sizeof(tr.fault.message), "write to read-only page");
    tr.step_count = 2;
    tr.steps[0] = (TranslationStep){ .step = 1, .result = STEP_PASS, .vpn = 2, .offset = 4, .page_size = 4096 };
    snprintf(tr.steps[0].name, sizeof(tr.steps[0].name), "SPLIT_ADDRESS");
    tr.steps[1] = (TranslationStep){ .step = 7, .result = STEP_FAIL };
    snprintf(tr.steps[1].name, sizeof(tr.steps[1].name), "PERMISSION_CHECK");
    snprintf(tr.steps[1].permissions, sizeof(tr.steps[1].permissions), "r-x");

    char *trace_out = render_trace(&tr, "editor", "SIGSEGV sent", false);
    assert(strstr(trace_out, "ACCESS  pid=1 (editor)  WRITE  vaddr=0x2004") != NULL);
    assert(strstr(trace_out, "┌────┬────────────────────────────────────────────┬────────┐") != NULL);
    assert(strstr(trace_out, "│ 1  │ Split: page=2, offset=4 (page size 4096)   │    ✔   │") != NULL);
    assert(strstr(trace_out, "│ 7  │ Permission: need W, page has r-x           │    ✘   │") != NULL);
    assert(strstr(trace_out, "[DENIED] PROTECTION_VIOLATION - write to read-only page") != NULL);
    free(trace_out);

    FaultStats fs = { .total_accesses = 10, .successful_accesses = 6, .total_faults = 4, .terminated_processes = 1 };
    fs.fault_counts[FAULT_OUT_OF_BOUNDS] = 1;
    fs.fault_counts[FAULT_INVALID_PAGE] = 1;
    fs.fault_counts[FAULT_PROTECTION_VIOLATION] = 2;
    TLBStats ts = { .hits = 5, .misses = 5, .total_lookups = 10, .hit_ratio = 50.0, .effective_access_time = 160.0 };
    MemoryStats ms = { .total_frames = 16, .free_frames = 10, .used_frames = 6, .utilization_pct = 37.5 };

    char *stats_out = render_stats(&fs, &ts, &ms, false);
    assert(strstr(stats_out, "Faults by type") != NULL);
    assert(strstr(stats_out, "PROTECTION_VIOLATION ██████████  2") != NULL);
    assert(strstr(stats_out, "TLB: hits=5 misses=5 hit ratio=50%   EAT=160ns") != NULL);
    assert(strstr(stats_out, "RAM Utilization: 6/16 frames (37.5%)") != NULL);
    free(stats_out);
}

static void test_dispatch_create_ps_pt_mem(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "create editor 4", &out));
    assert(strstr(out.text, "Created process 'editor' with PID 1") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "ps", &out));
    assert(strstr(out.text, "editor") != NULL && strstr(out.text, "Running") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "pt 1", &out));
    assert(strstr(out.text, "Page table of PID 1 (editor)") != NULL);
    assert(strstr(out.text, "r - x") != NULL && strstr(out.text, "r w -") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "mem", &out));
    assert(strstr(out.text, "Owner:  K  K  1  1  1  1") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_read_and_tlb_caching(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "create editor 4", &out));
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "read 1 0x1010", &out));
    assert(strstr(out.text, "[OK] pid=1 READ 0x1010") != NULL);
    assert(strstr(out.text, "TLB: MISS") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "read 1 0x1010", &out));
    assert(strstr(out.text, "[OK] pid=1 READ 0x1010") != NULL);
    assert(strstr(out.text, "TLB: HIT") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_write_code_terminates_and_reclaims(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "create editor 4", &out));
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "write 1 0x1000", &out));
    assert(strstr(out.text, "[DENIED] pid=1 WRITE 0x1000 -> PROTECTION_VIOLATION") != NULL);
    assert(strstr(out.text, "OS action: SIGSEGV") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "ps", &out));
    assert(strstr(out.text, "Terminated") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "mem", &out));
    assert(strstr(out.text, "used: 2/16") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_unknown_command_suggestion(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(!dispatch_command(&sess, "confit", &out));
    assert(out.exit_code == 2);
    assert(strstr(out.text, "Unknown command 'confit'. Type 'help'. Did you mean 'config'?") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_fork_cow(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "create parent 4", &out));
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "fork 1", &out));
    assert(strstr(out.text, "Forked PID 1 -> Created Child PID 2") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "write 2 0x2000", &out));
    assert(strstr(out.text, "[OK] pid=2 WRITE 0x2000") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "pt 2", &out));
    assert(strstr(out.text, "r w -") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_segmentation_mode(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "config set mode segmentation", &out));
    cmd_outcome_free(&out);
    assert(dispatch_command(&sess, "create seg_proc 4", &out));
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "read 1 0x0100", &out));
    assert(strstr(out.text, "[OK] pid=1 READ 0x0100 -> segment 'code'") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, "write 1 0x0100", &out));
    assert(strstr(out.text, "[DENIED] pid=1 WRITE 0x0100 -> PROTECTION_VIOLATION") != NULL);
    cmd_outcome_free(&out);
}

static void test_dispatch_scenarios_and_exports(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.color = false;
    sys_session_init(&sess, &cfg);

    CommandOutcome out;
    assert(dispatch_command(&sess, "scenario run 7", &out));
    assert(strstr(out.text, "Shared Page Misuse") != NULL);
    assert(strstr(out.text, "PROTECTION_VIOLATION") != NULL);
    cmd_outcome_free(&out);

#ifdef _WIN32
    const char *csv_path = "memsim_test_log.csv";
    const char *json_path = "memsim_test_stats.json";
#else
    const char *csv_path = "/tmp/memsim_test_log.csv";
    const char *json_path = "/tmp/memsim_test_stats.json";
#endif

    char cmd_csv[128], cmd_json[128];
    snprintf(cmd_csv, sizeof(cmd_csv), "export log %s", csv_path);
    snprintf(cmd_json, sizeof(cmd_json), "export stats %s", json_path);

    assert(dispatch_command(&sess, cmd_csv, &out));
    assert(strstr(out.text, "Exported 3 access log entries") != NULL);
    cmd_outcome_free(&out);

    assert(dispatch_command(&sess, cmd_json, &out));
    assert(strstr(out.text, "Exported system statistics") != NULL);
    cmd_outcome_free(&out);

    remove(csv_path);
    remove(json_path);
}

int main(void) {
    printf("======================================================\n");
    printf("   MEMORY PROTECTION SIMULATOR - CLI UNIT TESTS (C)\n");
    printf("======================================================\n\n");

    RUN_TEST(test_tokenize);
    RUN_TEST(test_parse_address);
    RUN_TEST(test_parse_permissions);
    RUN_TEST(test_parse_access_type);
    RUN_TEST(test_parse_positive_int);
    RUN_TEST(test_levenshtein_and_suggestions);
    RUN_TEST(test_strip_ansi_and_pad_visible);
    RUN_TEST(test_render_config_and_trace_and_stats);
    RUN_TEST(test_dispatch_create_ps_pt_mem);
    RUN_TEST(test_dispatch_read_and_tlb_caching);
    RUN_TEST(test_dispatch_write_code_terminates_and_reclaims);
    RUN_TEST(test_dispatch_unknown_command_suggestion);
    RUN_TEST(test_dispatch_fork_cow);
    RUN_TEST(test_dispatch_segmentation_mode);
    RUN_TEST(test_dispatch_scenarios_and_exports);

    printf("\n======================================================\n");
    printf(" ALL CLI TESTS PASSED: %d / %d tests succeeded!\n", g_passed, g_total);
    printf("======================================================\n\n");
    return 0;
}
