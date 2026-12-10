// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include <stddef.h>
#include <stdint.h>

// https URL only. Userinfo (user:pass@host) is rejected so a secret cannot
// hide in the host we would otherwise send in a header.
bool url_split(const char* url, char* host, size_t host_cap, char* path,
               size_t path_cap, uint16_t* port, char* err, size_t err_cap);
