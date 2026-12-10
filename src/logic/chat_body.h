// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>

struct ChatTurn {
    const char* role;
    const char* content;
};

bool build_chat_body(char* dst, size_t cap, const char* model, const char* system,
                     const ChatTurn* turns, int nturns, int max_tokens);
