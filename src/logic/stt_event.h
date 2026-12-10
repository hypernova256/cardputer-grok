// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

enum class SttKind { Ignore, Ready, Partial, Done, Error };

struct SttEvent {
    SttKind kind;
    bool is_final;
    bool speech_final;
    char text[160];
    char message[80];
};

// One JSON websocket text frame from wss://api.x.ai/v1/stt.
SttKind stt_parse_event(const char* json, SttEvent* out);
