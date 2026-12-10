// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>
#include <stdint.h>

// Splits a byte stream into lines. CR is stripped. A line longer than the
// buffer is dropped so one huge SSE frame cannot overrun the stack.

struct LineBuf {
    char data[512];
    size_t len;
    bool drop;
};

typedef void (*LineFn)(const char* line, void* ctx);

void line_buf_init(LineBuf* b);
void line_buf_write(LineBuf* b, const uint8_t* p, size_t n, LineFn fn, void* ctx);
