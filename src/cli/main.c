#include "commands.h"
#include "syscalls.h"
#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

static volatile sig_atomic_t g_sigint_received = 0;

static void handle_sigint(int sig) {
    (void)sig;
    g_sigint_received = 1;
}

static void print_usage(void) {
    printf("\nMemory Protection Simulator CLI\n"
           "Usage:\n"
           "  ./memsim [options]\n"
           "  ./memsim -c \"<command>\"\n"
           "  ./memsim --script <file.msim>\n\n"
           "Options:\n"
           "  --no-color       Disable colored output\n"
           "  --frames <n>     Physical RAM frames (default 16)\n"
           "  --pagesize <n>   Page size in bytes: 256, 1024, or 4096 (default 4096)\n"
           "  --mode <mode>    Architecture: paging or segmentation (default paging)\n"
           "  --json           Print output as JSON objects\n"
           "  --quiet, -q      Suppress greeting banner\n"
           "  -c \"<command>\"   Execute a single command and exit\n"
           "  --script <file>  Execute a batch script file\n"
           "  -h, --help       Show this help message\n\n");
}

static void emit_outcome(const SimSession *sess, const CommandOutcome *res) {
    if (sess->config.json) {
        if (res->json && res->json[0] != '\0') {
            printf("%s\n", res->json);
        } else {
            printf("{\"ok\":%s,\"message\":\"%s\"}\n", res->ok ? "true" : "false", res->text ? res->text : "");
        }
    } else if (res->text && res->text[0] != '\0') {
        printf("%s\n", res->text);
    }
}

static int run_command_mode(SimSession *sess, const char *cmd_str) {
    char *copy = (char *)malloc(strlen(cmd_str) + 1);
    if (!copy) return 1;
    memcpy(copy, cmd_str, strlen(cmd_str) + 1);

    /* Count non-empty subcommands first for multi-command echo */
    int total = 0;
    for (char *p = copy; *p; ) {
        while (*p == ';' || *p == '\n' || *p == '\r' || isspace((unsigned char)*p)) p++;
        if (*p == '\0') break;
        total++;
        while (*p && *p != ';' && *p != '\n') p++;
    }

    int last_code = 0;
    char *p = copy;
    while (*p) {
        while (*p == ';' || *p == '\n' || *p == '\r' || isspace((unsigned char)*p)) p++;
        if (*p == '\0') break;

        char *start = p;
        while (*p && *p != ';' && *p != '\n') p++;
        if (*p != '\0') *p++ = '\0';

        size_t len = strlen(start);
        while (len > 0 && isspace((unsigned char)start[len - 1])) start[--len] = '\0';
        if (len == 0) continue;

        if (total > 1 && !sess->config.json && !sess->config.quiet) {
            printf("> %s\n", start);
        }

        CommandOutcome res;
        dispatch_command(sess, start, &res);
        emit_outcome(sess, &res);
        bool stop = (!res.ok && res.exit_code == 2);
        cmd_outcome_free(&res);

        if (stop) {
            last_code = 2;
            break;
        }
    }

    free(copy);
    return last_code;
}

static int run_script_mode(SimSession *sess, const char *script_file) {
    FILE *fp = fopen(script_file, "r");
    if (!fp) {
        fprintf(stderr, "Error: Script file not found: %s\n", script_file);
        return 3;
    }

    char line_buf[1024];
    int line_num = 0;
    while (fgets(line_buf, sizeof(line_buf), fp) != NULL) {
        line_num++;
        char *p = line_buf;
        while (*p && isspace((unsigned char)*p)) p++;
        size_t len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) p[--len] = '\0';
        if (len == 0 || p[0] == '#') continue;

        if (!sess->config.json && !sess->config.quiet) {
            printf("> %s\n", p);
        }

        CommandOutcome res;
        dispatch_command(sess, p, &res);
        emit_outcome(sess, &res);

        if (!res.ok && res.exit_code == 2) {
            fprintf(stderr, "Batch execution error on line %d: %s\n", line_num, res.error);
            cmd_outcome_free(&res);
            fclose(fp);
            return 2;
        }
        cmd_outcome_free(&res);
    }

    fclose(fp);
    return 0;
}

static int run_repl(SimSession *sess) {
#ifdef _WIN32
    signal(SIGINT, handle_sigint);
#else
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa, NULL);
#endif

    if (!sess->config.quiet && !sess->config.json) {
        printf("Memory Protection Simulator Interactive CLI (Type \"help\" for commands, \"exit\" to quit)\n");
        printf("Paging Architecture: %d frames x %dB | Mode: %s\n\n",
               sess->config.frames, sess->config.page_size, sim_mode_str(sess->config.mode));
    }

    char line_buf[1024];
    while (1) {
        printf("memsim> ");
        fflush(stdout);

        if (fgets(line_buf, sizeof(line_buf), stdin) == NULL) {
            if (g_sigint_received) {
                g_sigint_received = 0;
                clearerr(stdin);
                printf("\nUse \"exit\" or Ctrl+D to quit.\n");
                continue;
            }
            printf("\n");
            break;
        }

        if (g_sigint_received) {
            g_sigint_received = 0;
        }

        char *p = line_buf;
        while (*p && isspace((unsigned char)*p)) p++;
        size_t len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) p[--len] = '\0';
        if (len == 0) continue;

        CommandOutcome res;
        dispatch_command(sess, p, &res);
        emit_outcome(sess, &res);
        bool should_exit = res.should_exit;
        cmd_outcome_free(&res);

        if (should_exit) break;
    }

    return 0;
}

int main(int argc, char **argv) {
    bool no_color = false;
    bool json = false;
    bool quiet = false;
    bool show_help = false;
    const char *command = NULL;
    const char *script_file = NULL;

    SimConfig cfg = sys_default_config();

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--no-color") == 0) {
            no_color = true;
        } else if (strcmp(arg, "--json") == 0) {
            json = true;
        } else if (strcmp(arg, "--quiet") == 0 || strcmp(arg, "-q") == 0) {
            quiet = true;
        } else if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
            show_help = true;
        } else if (strcmp(arg, "-c") == 0 && i + 1 < argc) {
            command = argv[++i];
        } else if (strcmp(arg, "--script") == 0 && i + 1 < argc) {
            script_file = argv[++i];
        } else if (strcmp(arg, "--frames") == 0 && i + 1 < argc) {
            cfg.frames = atoi(argv[++i]);
        } else if (strcmp(arg, "--pagesize") == 0 && i + 1 < argc) {
            cfg.page_size = atoi(argv[++i]);
        } else if (strcmp(arg, "--mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (tolower((unsigned char)m[0]) == 's') cfg.mode = MODE_SEGMENTATION;
            else cfg.mode = MODE_PAGING;
        }
    }

    if (show_help) {
        print_usage();
        return 0;
    }

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE) {
        DWORD mode = 0;
        if (GetConsoleMode(hOut, &mode)) {
            SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
    }
    bool is_piped = !_isatty(_fileno(stdout));
#else
    bool is_piped = !isatty(STDOUT_FILENO);
#endif
    bool enable_color = !no_color && !json && !is_piped && (getenv("NO_COLOR") == NULL);

    cfg.color = enable_color;
    cfg.json = json;
    cfg.quiet = quiet;

    SimSession sess;
    sys_session_init(&sess, &cfg);

    int exit_code = 0;
    if (command != NULL) {
        exit_code = run_command_mode(&sess, command);
    } else if (script_file != NULL) {
        exit_code = run_script_mode(&sess, script_file);
    } else {
        exit_code = run_repl(&sess);
    }

    sys_session_destroy(&sess);
    return exit_code;
}
