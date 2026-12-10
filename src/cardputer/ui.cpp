// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "ui.h"

#include "screen_text.h"

#include <M5Cardputer.h>
#include <string.h>

static constexpr int kRows = 16;
static constexpr int kLog = 32;
static constexpr int kVisible = 11;

static char s_log[kLog][41];
static int s_log_n = 0;
static int s_scroll = 0;  // 0 = tail
static char s_status[41];
static char s_pending[41];
static char s_input[2][41];
static char s_hint[41];
static char s_cache[kRows][41];
static uint16_t s_cache_fg[kRows];
static bool s_ready = false;

static uint16_t s_bg;
static uint16_t s_fg;
static uint16_t s_dim;
static uint16_t s_bar;
static uint16_t s_bar_fg;
static uint16_t s_warn;

static void blank(char* line) {
    line[0] = 0;
}

static void copy_line(char* dst, const char* src) {
    if (!src) {
        dst[0] = 0;
        return;
    }
    size_t i = 0;
    for (; src[i] && i < 40; ++i) {
        dst[i] = src[i];
    }
    dst[i] = 0;
}

void ui_begin() {
    auto& d = M5Cardputer.Display;
    if (d.width() < d.height()) {
        d.setRotation((d.getRotation() + 1) & 3);
    }
    d.setFont(&fonts::Font0);
    d.setTextSize(1);
    s_bg = d.color565(4, 16, 10);
    s_fg = d.color565(120, 255, 170);
    s_dim = d.color565(40, 120, 80);
    s_bar = d.color565(150, 255, 190);
    s_bar_fg = d.color565(4, 20, 12);
    s_warn = d.color565(255, 176, 48);
    d.fillScreen(s_bg);
    d.setTextColor(s_fg, s_bg);
    for (int i = 0; i < kRows; ++i) {
        s_cache[i][0] = 0;
        s_cache_fg[i] = 0;
    }
    blank(s_status);
    blank(s_pending);
    blank(s_hint);
    blank(s_input[0]);
    blank(s_input[1]);
    s_ready = true;
}

void ui_clear_log() {
    s_log_n = 0;
    s_scroll = 0;
}

void ui_log(const char* text) {
    if (!text) {
        return;
    }
    char lines[8][41];
    bool truncated = false;
    int n = wrap_lines(text, 40, lines, 8, &truncated);
    if (n == 0) {
        copy_line(s_log[s_log_n % kLog], "");
        // keep a blank? skip empty wraps
        return;
    }
    for (int i = 0; i < n; ++i) {
        copy_line(s_log[s_log_n % kLog], lines[i]);
        ++s_log_n;
    }
    if (truncated) {
        copy_line(s_log[s_log_n % kLog], "...");
        ++s_log_n;
    }
    s_scroll = 0;
}

void ui_set_status(const char* line) { copy_line(s_status, line); }
void ui_set_pending(const char* line) { copy_line(s_pending, line); }
void ui_set_hint(const char* hint) { copy_line(s_hint, hint); }

void ui_set_input(const char* prompt, const char* text, bool cursor) {
    render_input(s_input[0], s_input[1], prompt, text, cursor);
}

static int log_held() {
    return s_log_n < kLog ? s_log_n : kLog;
}

void ui_scroll(int delta) {
    int held = log_held();
    int max_back = held > kVisible ? held - kVisible : 0;
    s_scroll += delta;
    if (s_scroll < 0) {
        s_scroll = 0;
    }
    if (s_scroll > max_back) {
        s_scroll = max_back;
    }
}

static void paint_row(int row, const char* text, uint16_t fg, uint16_t bg) {
    if (!s_ready) {
        return;
    }
    char shown[41];
    memset(shown, ' ', 40);
    shown[40] = 0;
    if (text) {
        size_t n = strlen(text);
        if (n > 40) {
            n = 40;
        }
        memcpy(shown, text, n);
    }
    if (s_cache_fg[row] == fg && memcmp(s_cache[row], shown, 41) == 0) {
        return;
    }
    memcpy(s_cache[row], shown, 41);
    s_cache_fg[row] = fg;
    auto& d = M5Cardputer.Display;
    int y = row * 8;
    d.fillRect(0, y, 240, 8, bg);
    d.setTextColor(fg, bg);
    d.setCursor(0, y);
    d.print(shown);
}

void ui_draw() {
    paint_row(0, s_status, s_bar_fg, s_bar);
    int held = log_held();
    int start = s_log_n - held;
    if (held > kVisible) {
        start = s_log_n - kVisible - s_scroll;
    }
    for (int row = 0; row < kVisible; ++row) {
        int idx = start + row;
        const char* text = "";
        if (idx >= 0 && idx < s_log_n) {
            text = s_log[idx % kLog];
        }
        uint16_t fg = (text[0] == '!') ? s_warn : s_fg;
        paint_row(1 + row, text, fg, s_bg);
    }
    paint_row(12, s_pending, s_dim, s_bg);
    paint_row(13, s_input[0], s_fg, s_bg);
    paint_row(14, s_input[1], s_fg, s_bg);
    paint_row(15, s_hint, s_dim, s_bg);
}
