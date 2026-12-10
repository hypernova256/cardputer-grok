// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stdint.h>

// Packed ESP-IDF CA bundle. See ca_bundle.cpp for the source pem.
extern const uint8_t kEspCaBundle[];
extern const unsigned kEspCaBundleLen;
