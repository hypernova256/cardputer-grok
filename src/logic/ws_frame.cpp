// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "ws_frame.h"

#include <string.h>

size_t ws_client_frame(uint8_t opcode, const uint8_t* data, size_t len,
                       const uint8_t mask[4], uint8_t* dst, size_t cap) {
    if (!dst || !mask) {
        return 0;
    }
    if (len > 0 && !data) {
        return 0;
    }
    size_t header = 2;
    if (len >= 126 && len <= 65535) {
        header = 4;
    } else if (len > 65535) {
        return 0;
    }
    size_t total = header + 4 + len;
    if (total > cap) {
        return 0;
    }
    dst[0] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (len < 126) {
        dst[1] = (uint8_t)(0x80 | len);
    } else {
        dst[1] = (uint8_t)(0x80 | 126);
        dst[2] = (uint8_t)((len >> 8) & 0xFF);
        dst[3] = (uint8_t)(len & 0xFF);
    }
    memcpy(dst + header, mask, 4);
    for (size_t i = 0; i < len; ++i) {
        dst[header + 4 + i] = data[i] ^ mask[i & 3];
    }
    return total;
}

void ws_rx_init(WsRx* rx) {
    memset(rx, 0, sizeof *rx);
}

WsFeed ws_rx_feed(WsRx* rx, const uint8_t* data, size_t n, size_t* consumed) {
    size_t used = 0;
    WsFeed result = WsFeed::NeedMore;
    while (used < n && result == WsFeed::NeedMore) {
        if (rx->state == 0) {
            if (rx->hdr_have < 2) {
                rx->hdr[rx->hdr_have++] = data[used++];
                if (rx->hdr_have < 2) {
                    continue;
                }
            }
            rx->fin = (rx->hdr[0] & 0x80) != 0;
            rx->opcode = rx->hdr[0] & 0x0F;
            rx->masked = (rx->hdr[1] & 0x80) != 0;
            uint8_t len7 = rx->hdr[1] & 0x7F;
            if (len7 == 127) {
                rx->error = true;
                result = WsFeed::Error;
                break;
            }
            if (len7 == 126) {
                rx->state = 1;
                rx->hdr_have = 0;
            } else {
                rx->payload_len = len7;
                rx->state = rx->masked ? 2 : 3;
            }
            continue;
        }
        if (rx->state == 1) {
            if (rx->hdr_have < 2) {
                rx->hdr[rx->hdr_have++] = data[used++];
                if (rx->hdr_have < 2) {
                    continue;
                }
            }
            rx->payload_len = ((uint64_t)rx->hdr[0] << 8) | rx->hdr[1];
            rx->state = rx->masked ? 2 : 3;
            rx->hdr_have = 0;
            continue;
        }
        if (rx->state == 2) {
            if (rx->mask_have < 4) {
                rx->mask[rx->mask_have++] = data[used++];
                if (rx->mask_have < 4) {
                    continue;
                }
            }
            rx->state = 3;
            continue;
        }
        if (rx->state == 3) {
            if (rx->payload_len == 0) {
                rx->have = 0;
                rx->payload[0] = 0;
                result = WsFeed::Frame;
                break;
            }
            while (used < n && rx->have < rx->payload_len && rx->have < sizeof rx->payload) {
                uint8_t byte = data[used++];
                if (rx->masked) {
                    byte ^= rx->mask[rx->have & 3];
                }
                rx->payload[rx->have++] = byte;
            }
            if (rx->have == sizeof rx->payload && rx->have < rx->payload_len) {
                rx->overflow = true;
                rx->state = 4;
                continue;
            }
            if (rx->have == rx->payload_len) {
                if (rx->have < sizeof rx->payload) {
                    rx->payload[rx->have] = 0;
                }
                result = WsFeed::Frame;
                break;
            }
            break;
        }
        if (rx->state == 4) {
            size_t left = (size_t)(rx->payload_len - rx->have);
            size_t avail = n - used;
            size_t take = left < avail ? left : avail;
            used += take;
            rx->have += take;
            if (rx->have >= rx->payload_len) {
                rx->error = true;
                result = WsFeed::Error;
                break;
            }
            break;
        }
        rx->error = true;
        result = WsFeed::Error;
        break;
    }
    if (consumed) {
        *consumed = used;
    }
    // After Frame or Error the payload stays in rx until ws_rx_init. The
    // caller feeds any leftover bytes only after that reset.
    return result;
}
