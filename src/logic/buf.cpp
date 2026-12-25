// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "buf.h"

#include <stdio.h>
#include <string.h>

void buf_init(Buf* b, char* data, size_t cap) {
    b->data = data;
    b->cap = cap;
    b->len = 0;
    b->ok = cap > 0;
    if (cap > 0) {
        data[0] = 0;
    }
}

void buf_add(Buf* b, char c) {
    if (!b->ok) {
        return;
    }
    if (b->len + 1 >= b->cap) {
        b->ok = false;
        return;
    }
    b->data[b->len++] = c;
    b->data[b->len] = 0;
}

void buf_adds(Buf* b, const char* s) {
    if (!s) {
        return;
    }
    while (*s) {
        buf_add(b, *s++);
    }
}

void buf_add_json_str(Buf* b, const char* s) {
    buf_add(b, '"');
    if (!s) {
        s = "";
    }
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            buf_add(b, '\\');
            buf_add(b, (char)c);
        } else if (c == '\n') {
            buf_adds(b, "\\n");
        } else if (c == '\r') {
            buf_adds(b, "\\r");
        } else if (c == '\t') {
            buf_adds(b, "\\t");
        } else if (c < 0x20) {
            char esc[8];
            snprintf(esc, sizeof esc, "\\u%04x", c);
            buf_adds(b, esc);
        } else {
            buf_add(b, (char)c);
        }
    }
    buf_add(b, '"');
}

void copy_str(char* dst, size_t cap, const char* src) {
    if (cap == 0) {
        return;
    }
    if (!src) {
        dst[0] = 0;
        return;
    }
    size_t i = 0;
    for (; i + 1 < cap && src[i]; ++i) {
        dst[i] = src[i];
    }
    dst[i] = 0;
}

void copy_clipped(char* dst, size_t cap, const char* src) {
    copy_str(dst, cap, src);
    if (!src || cap < 4 || strlen(src) < cap) {
        return;
    }
    size_t end = cap - 4;
    while (end > 0 && ((unsigned char)src[end] & 0xC0) == 0x80) {
        --end;
    }
    memcpy(dst + end, "...", 4);
}
