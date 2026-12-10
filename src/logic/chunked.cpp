// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "chunked.h"

#include <string.h>

enum { kSize = 0, kExt = 1, kSizeCr = 2, kData = 3, kDataCr = 4, kDone = 5, kErr = 6 };

void chunked_init(ChunkedDec* d) {
    memset(d, 0, sizeof *d);
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

size_t chunked_feed(ChunkedDec* d, const uint8_t* in, size_t n, uint8_t* out,
                    size_t out_cap, size_t* consumed) {
    size_t used = 0;
    size_t wrote = 0;
    while (used < n && d->state != kDone && d->state != kErr) {
        unsigned char c = in[used];
        if (d->state == kSize) {
            if (c == '\n') {
                d->state = kErr;
                break;
            }
            if (c == '\r') {
                d->state = kSizeCr;
                ++used;
                continue;
            }
            if (c == ';') {
                d->state = kExt;
                ++used;
                continue;
            }
            int h = hex_val((char)c);
            if (h < 0 || d->size > 0x0FFFFF) {
                d->state = kErr;
                break;
            }
            d->size = (d->size << 4) | h;
            ++used;
            continue;
        }
        if (d->state == kExt) {
            if (c == '\r') {
                d->state = kSizeCr;
            }
            ++used;
            continue;
        }
        if (d->state == kSizeCr) {
            if (c != '\n') {
                d->state = kErr;
                break;
            }
            ++used;
            if (d->size == 0) {
                d->state = kDone;
                d->done = true;
                break;
            }
            d->have = 0;
            d->state = kData;
            continue;
        }
        if (d->state == kData) {
            if (wrote >= out_cap) {
                break;
            }
            out[wrote++] = c;
            ++used;
            ++d->have;
            if (d->have == d->size) {
                d->state = kDataCr;
                d->size = 0;
            }
            continue;
        }
        if (d->state == kDataCr) {
            // Expect \r\n after the chunk. Track it in size_len: 0 wait CR, 1 wait LF.
            if (d->size_len == 0) {
                if (c != '\r') {
                    d->state = kErr;
                    break;
                }
                d->size_len = 1;
                ++used;
                continue;
            }
            if (c != '\n') {
                d->state = kErr;
                break;
            }
            d->size_len = 0;
            d->state = kSize;
            ++used;
            continue;
        }
        d->state = kErr;
        break;
    }
    if (d->state == kErr) {
        d->error = true;
    }
    if (consumed) {
        *consumed = used;
    }
    return wrote;
}
