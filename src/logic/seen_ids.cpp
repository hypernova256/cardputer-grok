// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "seen_ids.h"

#include <string.h>

void seen_ids_init(SeenIds* s) {
    memset(s, 0, sizeof *s);
}

bool seen_ids_has(const SeenIds* s, const char* id) {
    if (!s || !id || !id[0]) {
        return false;
    }
    int n = s->count < 8 ? s->count : 8;
    for (int i = 0; i < n; ++i) {
        if (strcmp(s->ids[i], id) == 0) {
            return true;
        }
    }
    return false;
}

bool seen_ids_check(SeenIds* s, const char* id) {
    if (!s || !id || !id[0]) {
        return false;
    }
    if (seen_ids_has(s, id)) {
        return true;
    }
    size_t i = 0;
    for (; i + 1 < sizeof s->ids[0] && id[i]; ++i) {
        s->ids[s->next][i] = id[i];
    }
    s->ids[s->next][i] = 0;
    s->next = (s->next + 1) % 8;
    if (s->count < 8) {
        ++s->count;
    }
    return false;
}
