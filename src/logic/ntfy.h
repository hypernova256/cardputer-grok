// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#pragma once

#include "budget.h"
#include "seen_ids.h"

#include <stddef.h>
#include <stdint.h>

enum class NtfyKind { Ignore, Message, Malformed };

struct NtfyNote {
    NtfyKind kind;
    char ntfy_id[40];
    char body[kNtfyBodyChars];
};

// One line from GET /<topic>/json. Keepalive and open events are ignored. A
// line that was cut short still yields its id and the start of its message.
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

// Which notes are replies to this boot, and where the next poll starts.
//
// The first good poll only marks the place: whatever is already on the topic
// is from before this boot. Until one succeeds nothing says which notes are
// old, so only a reply to an id sent since boot is let through.
struct NtfyInbox {
    char cursor[40];
    bool anchored;
    SeenIds seen;
    SeenIds sent;
};

void ntfy_inbox_init(NtfyInbox* in);

// Call before the webhook POST, so a fast reply is already expected.
void ntfy_inbox_sent(NtfyInbox* in, const char* id);

// `since` for the next poll.
const char* ntfy_inbox_since(const NtfyInbox* in);

// True when the note is a new reply to show. Moves the cursor either way.
bool ntfy_inbox_accept(NtfyInbox* in, const NtfyNote& note, ReplyBody* out);

// Call after a poll whose body arrived in full.
void ntfy_inbox_polled(NtfyInbox* in);

// Splits a poll body into lines. Unlike LineBuf, a long line is cut to the
// buffer and delivered.
struct NtfyLines {
    char data[kNtfyLineChars];
    size_t len;
};

void ntfy_lines_init(NtfyLines* b);
void ntfy_lines_write(NtfyLines* b, const uint8_t* p, size_t n,
                      void (*fn)(const char* line, void* ctx), void* ctx);
