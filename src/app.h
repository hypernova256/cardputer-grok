// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

void app_setup();
void app_loop();

// Keyboard edges. Defined here so the Cardputer key scanner does not grow
// its own copy of the task state machine.
void app_on_char(char c);
void app_on_backspace();
void app_on_enter();
void app_on_esc();
void app_on_volume(int delta);
void app_on_scroll(int delta);
void app_on_ptt(bool down);
