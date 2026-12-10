// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "line_buf.h"

void line_buf_init(LineBuf* b) {
    b->len = 0;
    b->drop = false;
    b->data[0] = 0;
}

void line_buf_write(LineBuf* b, const uint8_t* p, size_t n, LineFn fn, void* ctx) {
    for (size_t i = 0; i < n; ++i) {
        char c = (char)p[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (!b->drop && fn) {
                b->data[b->len] = 0;
                fn(b->data, ctx);
            }
            b->len = 0;
            b->drop = false;
            b->data[0] = 0;
            continue;
        }
        if (b->drop) {
            continue;
        }
        if (b->len + 1 >= sizeof b->data) {
            b->drop = true;
            b->len = 0;
            continue;
        }
        b->data[b->len++] = c;
    }
}
