// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include "budget.h"

#include <stddef.h>

enum class NtfyKind { Ignore, Message, Malformed };

struct NtfyNote {
    NtfyKind kind;
    char ntfy_id[40];
    char body[kReplyChars];
};

// One line from GET /<topic>/json. Keepalive and open events are ignored.
NtfyKind ntfy_parse_line(const char* line, NtfyNote* out);

enum class ReplyKind { Empty, Json, Plain };

struct ReplyBody {
    ReplyKind kind;
    bool has_id;
    char id[8];
    char text[kReplyChars];
};

// The routine posts a JSON object {"id","text"}. Anything else is plain text
// and is only matched when exactly one task is waiting.
ReplyKind reply_parse(const char* body, ReplyBody* out);

// /<topic>/json?poll=1&since=<since>. `since` empty becomes "latest".
bool ntfy_poll_path(char* dst, size_t cap, const char* topic, const char* since);
