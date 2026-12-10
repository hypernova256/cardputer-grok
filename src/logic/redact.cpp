// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "redact.h"

#include <string.h>

static void mask_span(char* start, size_t n) {
    if (n <= 3) {
        memset(start, '*', n);
        return;
    }
    memcpy(start, "***", 3);
    memmove(start + 3, start + n, strlen(start + n) + 1);
}

static void mask_all(char* text, const char* needle) {
    if (!needle || strlen(needle) < 6) {
        return;
    }
    size_t n = strlen(needle);
    char* p = text;
    while ((p = strstr(p, needle)) != 0) {
        mask_span(p, n);
        p += 3;
    }
}

void redact_text(char* text, const char* const* secrets, int secret_count) {
    if (!text) {
        return;
    }
    if (secrets) {
        for (int i = 0; i < secret_count; ++i) {
            mask_all(text, secrets[i]);
        }
    }
    char* p = text;
    while ((p = strstr(p, "Bearer ")) != 0) {
        char* tok = p + 7;
        size_t n = 0;
        while (tok[n] && tok[n] != ' ' && tok[n] != '\n' && tok[n] != '\r' && tok[n] != '"' &&
               tok[n] != '\'') {
            ++n;
        }
        if (n > 0) {
            mask_span(tok, n);
        }
        p += 7;
    }
}
