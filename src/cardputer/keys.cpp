// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "keys.h"

#include "app.h"

#include <M5Cardputer.h>
#include <string.h>

// Opt is push-to-talk. M5Cardputer 1.1.1 reports it as keysState().opt.
// That release maps Fn, but it does not expose the fn legends (esc, arrows)
// on KeysState. Those legends are the key coordinates below, matching the
// ADV keycaps: Fn+` esc, Fn+; up, Fn+. down, Fn+, left, Fn+/ right.
// Backspace arrives as keysState().del.

static bool s_prev_opt = false;
static bool s_ptt = false;
static bool s_prev_enter = false;
static bool s_prev_esc = false;
static bool s_prev_up = false;
static bool s_prev_down = false;
static bool s_prev_left = false;
static bool s_prev_right = false;
static bool s_prev_bs = false;
static uint32_t s_bs_at = 0;
static char s_held[12];
static int s_held_n = 0;

static void fn_layer(bool* esc, bool* up, bool* down, bool* left, bool* right) {
    *esc = *up = *down = *left = *right = false;
    for (const auto& pos : M5Cardputer.Keyboard.keyList()) {
        if (pos.y == 0 && pos.x == 0) *esc = true;
        if (pos.y == 2 && pos.x == 11) *up = true;
        if (pos.y == 3 && pos.x == 11) *down = true;
        if (pos.y == 3 && pos.x == 10) *left = true;
        if (pos.y == 3 && pos.x == 12) *right = true;
    }
}

void keys_poll() {
    M5Cardputer.update();
    auto state = M5Cardputer.Keyboard.keysState();
    bool esc = false;
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    if (state.fn) {
        fn_layer(&esc, &up, &down, &left, &right);
    }

    if (state.opt && !s_prev_opt) {
        bool alone = state.word.empty() && !state.fn && !state.enter && !state.del;
        if (alone) {
            s_ptt = true;
            app_on_ptt(true);
        }
    }
    if (!state.opt && s_ptt) {
        s_ptt = false;
        app_on_ptt(false);
    }
    s_prev_opt = state.opt;

    if (s_ptt) {
        if (esc && !s_prev_esc) {
            app_on_esc();
        }
        s_prev_esc = esc;
        return;
    }

    if (up && !s_prev_up) {
        app_on_volume(1);
    }
    if (down && !s_prev_down) {
        app_on_volume(-1);
    }
    if (left && !s_prev_left) {
        app_on_scroll(1);
    }
    if (right && !s_prev_right) {
        app_on_scroll(-1);
    }
    s_prev_up = up;
    s_prev_down = down;
    s_prev_left = left;
    s_prev_right = right;

    if (state.enter && !s_prev_enter) {
        app_on_enter();
    }
    s_prev_enter = state.enter;

    if (esc && !s_prev_esc) {
        app_on_esc();
    }
    s_prev_esc = esc;

    uint32_t now = millis();
    if (state.del && !s_prev_bs) {
        app_on_backspace();
        s_bs_at = now;
    } else if (state.del && now - s_bs_at > 380) {
        app_on_backspace();
        s_bs_at = now - 300;
    }
    s_prev_bs = state.del;

    char cur[12];
    int n = 0;
    // Fn is held for volume, scroll, and esc. This library still puts the
    // unshifted letter in word, so swallow it until Fn is released.
    if (!state.fn) {
        for (char c : state.word) {
            if (n < (int)sizeof cur) {
                cur[n++] = c;
            }
        }
    }
    bool used[12] = {};
    for (int i = 0; i < n; ++i) {
        bool found = false;
        for (int j = 0; j < s_held_n; ++j) {
            if (!used[j] && s_held[j] == cur[i]) {
                used[j] = true;
                found = true;
                break;
            }
        }
        if (!found && cur[i] >= 32 && cur[i] < 127) {
            app_on_char(cur[i]);
        }
    }
    memcpy(s_held, cur, (size_t)n);
    s_held_n = n;
}
