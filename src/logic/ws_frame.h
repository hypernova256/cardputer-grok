// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>
#include <stdint.h>

// Client-to-server websocket frame. The mask is passed in so tests are
// deterministic; the firmware fills it from the hardware RNG.
// opcode: 1 text, 2 binary, 8 close, 9 ping, 10 pong.
size_t ws_client_frame(uint8_t opcode, const uint8_t* data, size_t len,
                       const uint8_t mask[4], uint8_t* dst, size_t cap);

struct WsRx {
    int state;
    uint8_t opcode;
    bool fin;
    bool masked;
    uint64_t payload_len;
    size_t have;
    uint8_t mask[4];
    int mask_have;
    uint8_t hdr[8];
    int hdr_have;
    uint8_t payload[3072];
    bool overflow;
    bool error;
};

enum class WsFeed { NeedMore, Frame, Error };

void ws_rx_init(WsRx* rx);

// Feed bytes. On Frame, the payload is in rx->payload (rx->have bytes) and
// the parser is reset for the next frame. On overflow the frame is skipped.
WsFeed ws_rx_feed(WsRx* rx, const uint8_t* data, size_t n, size_t* consumed);
