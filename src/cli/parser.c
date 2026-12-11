#include "parser.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int tokenize(const char *input, char tokens[MAX_TOKENS][MAX_TOKEN_LEN], int max_tokens) {
    if (!input || !tokens || max_tokens <= 0) return 0;

    int count = 0;
    char current[MAX_TOKEN_LEN];
    size_t cur_len = 0;
    bool in_double = false;
    bool in_single = false;
    bool escaped = false;

    for (size_t i = 0; input[i] != '\0'; i++) {
        char ch = input[i];

        if (escaped) {
            if (cur_len + 1 < MAX_TOKEN_LEN) current[cur_len++] = ch;
            escaped = false;
            continue;
        }
        if (ch == '\\') {
            escaped = true;
            continue;
        }
        if (ch == '#' && !in_double && !in_single) {
            break;
        }
        if (ch == '"' && !in_single) {
            in_double = !in_double;
            continue;
        }
        if (ch == '\'' && !in_double) {
            in_single = !in_single;
            continue;
        }
        if (isspace((unsigned char)ch) && !in_double && !in_single) {
            if (cur_len > 0) {
                if (count < max_tokens) {
                    current[cur_len] = '\0';
                    snprintf(tokens[count++], MAX_TOKEN_LEN, "%s", current);
                }
                cur_len = 0;
            }
        } else {
            if (cur_len + 1 < MAX_TOKEN_LEN) current[cur_len++] = ch;
        }
    }

    if (cur_len > 0 && count < max_tokens) {
        current[cur_len] = '\0';
        snprintf(tokens[count++], MAX_TOKEN_LEN, "%s", current);
    }

    return count;
}

static void trim_copy(const char *src, char *dst, size_t dst_sz) {
    if (!src || !dst || dst_sz == 0) return;
    while (*src && isspace((unsigned char)*src)) src++;
    size_t len = strlen(src);
    while (len > 0 && isspace((unsigned char)src[len - 1])) len--;
    if (len >= dst_sz) len = dst_sz - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

bool parse_address(const char *str, long long *out_val, bool *out_is_hex, char *err, size_t err_sz) {
    if (!str) {
        if (err) snprintf(err, err_sz, "Address must be a non-empty string");
        return false;
    }

    char s[128];
    trim_copy(str, s, sizeof(s));
    if (s[0] == '\0') {
        if (err) snprintf(err, err_sz, "Address must be a non-empty string");
        return false;
    }

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (s[2] == '\0') {
            if (err) snprintf(err, err_sz, "Invalid address format '%s'. Use hex (0x1000) or decimal (4096).", str);
            return false;
        }
        for (size_t i = 2; s[i] != '\0'; i++) {
            if (!isxdigit((unsigned char)s[i])) {
                if (err) snprintf(err, err_sz, "Invalid address format '%s'. Use hex (0x1000) or decimal (4096).", str);
                return false;
            }
        }
        errno = 0;
        unsigned long long val = strtoull(s + 2, NULL, 16);
        if (errno == ERANGE || val > (unsigned long long)LLONG_MAX) {
            if (err) snprintf(err, err_sz, "Hex address out of safe range: %s", s);
            return false;
        }
        if (out_val) *out_val = (long long)val;
        if (out_is_hex) *out_is_hex = true;
        return true;
    }

    for (size_t i = 0; s[i] != '\0'; i++) {
        if (!isdigit((unsigned char)s[i])) {
            if (err) snprintf(err, err_sz, "Invalid address format '%s'. Use hex (0x1000) or decimal (4096).", str);
            return false;
        }
    }
    errno = 0;
    unsigned long long val = strtoull(s, NULL, 10);
    if (errno == ERANGE || val > (unsigned long long)LLONG_MAX) {
        if (err) snprintf(err, err_sz, "Decimal address out of safe range: %s", s);
        return false;
    }
    if (out_val) *out_val = (long long)val;
    if (out_is_hex) *out_is_hex = false;
    return true;
}

bool parse_permissions(const char *str, Permissions *out_perms, char *out_mask, size_t mask_sz, char *err, size_t err_sz) {
    if (!str) {
        if (err) snprintf(err, err_sz, "Permission mask must be a 3-character string like rwx or r-x");
        return false;
    }
    char s[32];
    trim_copy(str, s, sizeof(s));
    if (s[0] == '\0') {
        if (err) snprintf(err, err_sz, "Permission mask must be a 3-character string like rwx or r-x");
        return false;
    }
    for (size_t i = 0; s[i]; i++) {
        s[i] = (char)tolower((unsigned char)s[i]);
    }
    if (strlen(s) != 3) {
        if (err) snprintf(err, err_sz, "Permission string '%s' must be exactly 3 characters (e.g. 'rwx', 'r-x', 'rw-')", str);
        return false;
    }

    char rc = s[0], wc = s[1], xc = s[2];
    if ((rc != 'r' && rc != '-') || (wc != 'w' && wc != '-') || (xc != 'x' && xc != '-')) {
        if (err) snprintf(err, err_sz, "Invalid permission characters in '%s'. Expected format: [r|-][w|-][x|-]", str);
        return false;
    }

    if (out_perms) {
        out_perms->read = (rc == 'r');
        out_perms->write = (wc == 'w');
        out_perms->execute = (xc == 'x');
        out_perms->user = true;
    }
    if (out_mask && mask_sz > 0) {
        snprintf(out_mask, mask_sz, "%c%c%c", rc, wc, xc);
    }
    return true;
}

bool parse_access_type(const char *str, AccessType *out_type) {
    if (!str) return false;
    char s[32];
    trim_copy(str, s, sizeof(s));
    for (size_t i = 0; s[i]; i++) s[i] = (char)tolower((unsigned char)s[i]);

    if (strcmp(s, "r") == 0 || strcmp(s, "read") == 0) {
        if (out_type) *out_type = ACCESS_READ;
        return true;
    }
    if (strcmp(s, "w") == 0 || strcmp(s, "write") == 0) {
        if (out_type) *out_type = ACCESS_WRITE;
        return true;
    }
    if (strcmp(s, "x") == 0 || strcmp(s, "exec") == 0 || strcmp(s, "execute") == 0) {
        if (out_type) *out_type = ACCESS_EXECUTE;
        return true;
    }
    return false;
}

bool parse_positive_int(const char *str, int min_val, int max_val, int *out_val, char *err, size_t err_sz) {
    if (!str) {
        if (err) snprintf(err, err_sz, "'(null)' is not a valid non-negative integer");
        return false;
    }
    char s[64];
    trim_copy(str, s, sizeof(s));
    if (s[0] == '\0') {
        if (err) snprintf(err, err_sz, "'%s' is not a valid non-negative integer", str);
        return false;
    }
    for (size_t i = 0; s[i]; i++) {
        if (!isdigit((unsigned char)s[i])) {
            if (err) snprintf(err, err_sz, "'%s' is not a valid non-negative integer", str);
            return false;
        }
    }

    errno = 0;
    long val = strtol(s, NULL, 10);
    if (errno == ERANGE || val > INT_MAX) {
        if (err) snprintf(err, err_sz, "Value %s out of integer range", str);
        return false;
    }
    if ((int)val < min_val || (int)val > max_val) {
        if (err) snprintf(err, err_sz, "Value %ld must be between %d and %d", val, min_val, max_val);
        return false;
    }
    if (out_val) *out_val = (int)val;
    return true;
}

int levenshtein_distance(const char *a, const char *b) {
    if (!a || !b) return 0;
    size_t la = strlen(a);
    size_t lb = strlen(b);
    if (la == 0) return (int)lb;
    if (lb == 0) return (int)la;

    if (la > 128) la = 128;
    if (lb > 128) lb = 128;

    int prev[129];
    int curr[129];
    for (size_t j = 0; j <= la; j++) prev[j] = (int)j;

    for (size_t i = 1; i <= lb; i++) {
        curr[0] = (int)i;
        for (size_t j = 1; j <= la; j++) {
            int cost = (a[j - 1] == b[i - 1]) ? 0 : 1;
            int sub = prev[j - 1] + cost;
            int ins = curr[j - 1] + 1;
            int del = prev[j] + 1;
            int m = sub < ins ? sub : ins;
            if (del < m) m = del;
            curr[j] = m;
        }
        memcpy(prev, curr, (la + 1) * sizeof(int));
    }

    return prev[la];
}

const char *find_closest_command(const char *candidate, const char *const *valid_cmds, int cmd_count, int max_distance) {
    if (!candidate || !valid_cmds || cmd_count <= 0) return NULL;

    char cand_lower[128];
    size_t i = 0;
    for (; candidate[i] && i + 1 < sizeof(cand_lower); i++) {
        cand_lower[i] = (char)tolower((unsigned char)candidate[i]);
    }
    cand_lower[i] = '\0';

    const char *best_match = NULL;
    int best_dist = max_distance + 1;

    for (int idx = 0; idx < cmd_count; idx++) {
        char cmd_lower[128];
        size_t j = 0;
        for (; valid_cmds[idx][j] && j + 1 < sizeof(cmd_lower); j++) {
            cmd_lower[j] = (char)tolower((unsigned char)valid_cmds[idx][j]);
        }
        cmd_lower[j] = '\0';

        int dist = levenshtein_distance(cand_lower, cmd_lower);
        if (dist < best_dist) {
            best_dist = dist;
            best_match = valid_cmds[idx];
        }
    }

    return (best_dist <= max_distance) ? best_match : NULL;
}
