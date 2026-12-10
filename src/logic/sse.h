// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>

// One SSE line from POST /v1/chat/completions?stream=true.
// The device speaks that endpoint. The same parser also accepts a Responses
// API "response.output_text.delta" event, so a stream-shape change is visible
// in tests instead of showing up as a blank screen.

enum class SseKind { Ignore, Content, Reasoning, Done, Error };

struct SseEvent {
    SseKind kind;
    char text[180];
};

SseKind sse_feed_line(const char* line, SseEvent* out);
