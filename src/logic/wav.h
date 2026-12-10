// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>
#include <stdint.h>

// TTS is requested as headerless 16-bit PCM. If a response still starts
// with a RIFF header, playback skips to the data chunk.

enum class WavPeek { Raw, NeedMore, Pcm };

struct WavInfo {
    WavPeek kind;
    size_t offset;
};

WavInfo wav_peek(const uint8_t* data, size_t n);
