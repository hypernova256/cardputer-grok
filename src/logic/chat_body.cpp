// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "chat_body.h"

#include "buf.h"

#include <stdio.h>

bool build_chat_body(char* dst, size_t cap, const char* model, const char* system,
                     const ChatTurn* turns, int nturns, int max_tokens) {
    Buf b;
    buf_init(&b, dst, cap);
    buf_adds(&b, "{\"model\":");
    buf_add_json_str(&b, model ? model : "grok-4.7");
    buf_adds(&b, ",\"stream\":true,\"max_tokens\":");
    char num[16];
    snprintf(num, sizeof num, "%d", max_tokens);
    buf_adds(&b, num);
    buf_adds(&b, ",\"messages\":[{\"role\":\"system\",\"content\":");
    buf_add_json_str(&b, system ? system : "");
    buf_add(&b, '}');
    for (int i = 0; i < nturns; ++i) {
        buf_adds(&b, ",{\"role\":");
        buf_add_json_str(&b, turns[i].role ? turns[i].role : "user");
        buf_adds(&b, ",\"content\":");
        buf_add_json_str(&b, turns[i].content ? turns[i].content : "");
        buf_add(&b, '}');
    }
    buf_adds(&b, "]}");
    return b.ok;
}
