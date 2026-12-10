// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>

static constexpr int kScreenCols = 40;

struct StatusView {
    bool grok;
    bool wifi_up;
    bool wifi_busy;
    int battery_percent;  // negative when unknown
    int pending;
    int volume;
    const char* note;
};

// Exactly 40 characters, space padded, NUL terminated.
void format_status(char out[41], const StatusView& view);

// Two 40-column input rows. `prompt` is two characters (" >" wait, "> " or "g>").
void render_input(char row1[41], char row2[41], const char* prompt, const char* text,
                  bool cursor);

// Wraps onto `cols`-wide lines. Returns how many lines were written.
int wrap_lines(const char* text, int cols, char out[][41], int max_lines, bool* truncated);

void prepare_tts_text(char* dst, size_t cap, const char* src);
