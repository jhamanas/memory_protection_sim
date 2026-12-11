#ifndef COMMANDS_H
#define COMMANDS_H

#include "syscalls.h"
#include <stdbool.h>

typedef struct {
    bool ok;
    bool should_exit;
    int exit_code; /* 0 = normal, 2 = unknown/syntax error, 3 = script file error */
    char *text;    /* Heap-allocated rendered output; free with cmd_outcome_free */
    char *json;    /* Heap-allocated JSON string when session.config.json is true */
    char error[MAX_MSG_LEN];
} CommandOutcome;

void cmd_outcome_free(CommandOutcome *out);
bool dispatch_command(SimSession *sess, const char *line, CommandOutcome *out);
const char *const *cmd_valid_names(int *out_count);

#endif /* COMMANDS_H */
