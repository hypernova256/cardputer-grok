// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll
//
// microSD config. This is Cardputer storage, not part of the portable
// pipeline: another board would replace this file and keep config_parse.

#pragma once

#include "config_parse.h"

#include <stddef.h>

bool storage_load(AppConfig* cfg, AudioPrefs* prefs, char* err, size_t err_cap);
bool storage_save_prefs(const AudioPrefs* prefs);
