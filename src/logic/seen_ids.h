// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#pragma once

// Remembers recent ntfy message ids. Polling with since= can hand the same
// message back when the server treats the cursor as inclusive.

struct SeenIds {
    char ids[8][40];
    int next;
    int count;
};

void seen_ids_init(SeenIds* s);

bool seen_ids_has(const SeenIds* s, const char* id);

// Returns true when `id` was already stored. A new id is stored.
bool seen_ids_check(SeenIds* s, const char* id);
