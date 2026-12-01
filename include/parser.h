#ifndef PARSER_H
#define PARSER_H

#include "constants.h"
#include <stdbool.h>
#include <stddef.h>

#define MAX_TOKENS    32
#define MAX_TOKEN_LEN 256

int tokenize(const char *input, char tokens[MAX_TOKENS][MAX_TOKEN_LEN], int max_tokens);
bool parse_address(const char *str, long long *out_val, bool *out_is_hex, char *err, size_t err_sz);
bool parse_permissions(const char *str, Permissions *out_perms, char *out_mask, size_t mask_sz, char *err, size_t err_sz);
bool parse_access_type(const char *str, AccessType *out_type);
bool parse_positive_int(const char *str, int min_val, int max_val, int *out_val, char *err, size_t err_sz);
int levenshtein_distance(const char *a, const char *b);
const char *find_closest_command(const char *candidate, const char *const *valid_cmds, int cmd_count, int max_distance);

#endif /* PARSER_H */
