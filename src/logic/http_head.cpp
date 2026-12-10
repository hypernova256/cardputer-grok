// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "http_head.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static void next_line(const char** p, char* line, size_t cap) {
    size_t n = 0;
    const char* s = *p;
    while (*s && *s != '\n' && n + 1 < cap) {
        if (*s != '\r') {
            line[n++] = *s;
        }
        ++s;
    }
    line[n] = 0;
    if (*s == '\n') {
        ++s;
    }
    *p = s;
}

static bool starts_ci(const char* s, const char* prefix) {
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return false;
        }
        ++s;
        ++prefix;
    }
    return true;
}

bool http_parse_headers(const char* block, HttpHead* out) {
    if (!block || !out) {
        return false;
    }
    out->status = 0;
    out->content_length = -1;
    out->chunked = false;
    char line[160];
    const char* p = block;
    next_line(&p, line, sizeof line);
    // "HTTP/1.1 200 OK"
    const char* sp = strchr(line, ' ');
    if (!sp || strncmp(line, "HTTP/", 5) != 0) {
        return false;
    }
    out->status = atoi(sp + 1);
    if (out->status <= 0) {
        return false;
    }
    while (*p) {
        next_line(&p, line, sizeof line);
        if (line[0] == 0) {
            break;
        }
        if (starts_ci(line, "content-length:")) {
            const char* v = strchr(line, ':');
            if (v) {
                out->content_length = atoi(v + 1);
            }
        } else if (starts_ci(line, "transfer-encoding:")) {
            const char* v = strchr(line, ':');
            if (v && strstr(v + 1, "chunked")) {
                out->chunked = true;
            }
        }
    }
    return true;
}
