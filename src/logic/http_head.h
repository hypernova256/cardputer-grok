// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

struct HttpHead {
    int status;
    int content_length;  // -1 when the length is not known
    bool chunked;
};

// `block` is the status line plus headers. A trailing blank line is optional.
// Header names are matched case-insensitively.
bool http_parse_headers(const char* block, HttpHead* out);
