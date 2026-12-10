// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

// Masks bearer tokens and any secret longer than 5 characters. Serial logs
// and on-screen HTTP errors go through this before they are shown.
void redact_text(char* text, const char* const* secrets, int secret_count);
