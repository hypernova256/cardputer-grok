// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "screen_text.h"

#include "budget.h"

#include <stdio.h>
#include <string.h>

void format_status(char out[41], const StatusView& view) {
    memset(out, ' ', 40);
    out[40] = 0;
    const char* mode = view.grok ? "GRK" : "BOT";
    memcpy(out, mode, 3);
    const char* wifi = view.wifi_busy ? "...." : (view.wifi_up ? "wifi" : "----");
    memcpy(out + 4, wifi, 4);
    char bat[8];
    if (view.battery_percent < 0) {
        memcpy(bat, " --%", 4);
    } else {
        unsigned pct = (unsigned)view.battery_percent;
        if (pct > 100) {
            pct = 100;
        }
        snprintf(bat, sizeof bat, "%3u%%", pct);
    }
    memcpy(out + 9, bat, 4);
    out[14] = 'p';
    out[15] = (view.pending < 0) ? '0' : (view.pending > 9 ? '*' : (char)('0' + view.pending));
    out[17] = 'v';
    int vol = view.volume;
    if (vol < 0) vol = 0;
    if (vol > 10) vol = 10;
    if (vol >= 10) {
        out[18] = '1';
        out[19] = '0';
    } else {
        out[18] = (char)('0' + vol);
        out[19] = ' ';
    }
    if (view.note && view.note[0]) {
        size_t n = strlen(view.note);
        if (n > 19) {
            n = 19;
        }
        memcpy(out + 21, view.note, n);
    }
}

void render_input(char row1[41], char row2[41], const char* prompt, const char* text,
                  bool cursor) {
    memset(row1, ' ', 40);
    memset(row2, ' ', 40);
    row1[40] = 0;
    row2[40] = 0;
    char prompt_buf[3] = {'>', ' ', 0};
    if (prompt && prompt[0]) {
        prompt_buf[0] = prompt[0];
        prompt_buf[1] = prompt[1] ? prompt[1] : ' ';
    }
    row1[0] = prompt_buf[0];
    row1[1] = prompt_buf[1];
    const char* src = text ? text : "";
    // 38 columns on row 1 after the prompt, 40 on row 2, minus one cell for
    // the cursor so the blink never pushes a character off the panel.
    char cells[78];
    memset(cells, ' ', sizeof cells);
    size_t len = strlen(src);
    size_t room = sizeof cells - 1;
    size_t start = len > room ? len - room : 0;
    size_t n = 0;
    for (size_t i = start; src[i] && n < room; ++i, ++n) {
        char c = src[i];
        cells[n] = (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    }
    if (cursor) {
        cells[n] = '_';
    }
    memcpy(row1 + 2, cells, 38);
    memcpy(row2, cells + 38, 40);
}

int wrap_lines(const char* text, int cols, char out[][41], int max_lines, bool* truncated) {
    if (truncated) {
        *truncated = false;
    }
    if (!text || cols < 1 || cols > 40 || max_lines <= 0) {
        return 0;
    }
    int lines = 0;
    const char* p = text;
    while (*p && lines < max_lines) {
        if (*p == '\r') {
            ++p;
            continue;
        }
        if (*p == '\n') {
            out[lines][0] = 0;
            ++lines;
            ++p;
            continue;
        }
        int take = 0;
        int last_space = -1;
        while (p[take] && p[take] != '\n' && p[take] != '\r' && take < cols) {
            if (p[take] == ' ') {
                last_space = take;
            }
            ++take;
        }
        int use = take;
        bool hard = false;
        if (p[take] && p[take] != '\n' && p[take] != '\r') {
            if (last_space > 0) {
                use = last_space;
            } else {
                hard = true;
            }
        }
        if (use <= 0) {
            use = 1;
            hard = true;
        }
        for (int i = 0; i < use && i < cols; ++i) {
            char c = p[i];
            out[lines][i] = (c == '\t') ? ' ' : c;
        }
        out[lines][use < cols ? use : cols] = 0;
        ++lines;
        p += use;
        if (!hard) {
            while (*p == ' ') {
                ++p;
            }
        }
    }
    if (*p && truncated) {
        *truncated = true;
    }
    return lines;
}

void prepare_tts_text(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) {
        return;
    }
    dst[0] = 0;
    if (!src) {
        return;
    }
    size_t w = 0;
    bool space = true;
    size_t limit = cap - 1;
    if (limit > (size_t)kTtsMaxChars) {
        limit = (size_t)kTtsMaxChars;
    }
    for (size_t i = 0; src[i] && w < limit; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (!space && w + 1 < limit) {
                dst[w++] = ' ';
                space = true;
            }
            continue;
        }
        if (c == '*' || c == '#' || c == '`') {
            continue;
        }
        dst[w++] = (char)c;
        space = false;
    }
    while (w > 0 && dst[w - 1] == ' ') {
        --w;
    }
    dst[w] = 0;
}
