// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

void ui_begin();
void ui_clear_log();
void ui_log(const char* text);
void ui_set_status(const char* line);
void ui_set_pending(const char* line);
void ui_set_input(const char* prompt, const char* text, bool cursor);
void ui_set_hint(const char* hint);
void ui_scroll(int delta);
void ui_draw();
