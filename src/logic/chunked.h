// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>
#include <stdint.h>

// HTTP/1.1 chunked body decoder. The ESP32 HTTP client leaves chunk framing
// on the raw socket, so chat and TTS streams go through this.

struct ChunkedDec {
    int state;
    int size;
    int have;
    bool done;
    bool error;
    char size_buf[8];
    int size_len;
};

void chunked_init(ChunkedDec* d);

// Writes decoded payload into `out`. Returns bytes written. `*consumed` is
// how much of `in` was used; call again with the rest if it is short of `n`
// because `out` filled up.
size_t chunked_feed(ChunkedDec* d, const uint8_t* in, size_t n, uint8_t* out,
                    size_t out_cap, size_t* consumed);
