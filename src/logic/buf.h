// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#pragma once

#include <stddef.h>
#include <stdint.h>

// Fixed buffer that stops writing when it fills, instead of overflowing.
struct Buf {
    char* data;
    size_t cap;
    size_t len;
    bool ok;
};

void buf_init(Buf* b, char* data, size_t cap);
void buf_add(Buf* b, char c);
void buf_adds(Buf* b, const char* s);
void buf_add_json_str(Buf* b, const char* s);

void copy_str(char* dst, size_t cap, const char* src);

// copy_str for text a person reads. When it does not fit, the copy ends in
// "..." and never in half a UTF-8 character.
void copy_clipped(char* dst, size_t cap, const char* src);
