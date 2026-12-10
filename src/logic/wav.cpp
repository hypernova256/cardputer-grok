// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "wav.h"

#include <string.h>

WavInfo wav_peek(const uint8_t* data, size_t n) {
    WavInfo info{WavPeek::Raw, 0};
    if (!data || n < 4) {
        info.kind = n < 4 ? WavPeek::NeedMore : WavPeek::Raw;
        return info;
    }
    if (memcmp(data, "RIFF", 4) != 0) {
        return info;
    }
    if (n < 12) {
        info.kind = WavPeek::NeedMore;
        return info;
    }
    if (memcmp(data + 8, "WAVE", 4) != 0) {
        return info;
    }
    for (size_t i = 12; i + 8 <= n; ++i) {
        if (memcmp(data + i, "data", 4) == 0) {
            info.kind = WavPeek::Pcm;
            info.offset = i + 8;
            return info;
        }
    }
    info.kind = n < 128 ? WavPeek::NeedMore : WavPeek::Raw;
    return info;
}
