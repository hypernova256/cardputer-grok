// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "url.h"

#include "buf.h"

#include <stdio.h>
#include <string.h>

bool url_split(const char* url, char* host, size_t host_cap, char* path,
               size_t path_cap, uint16_t* port, char* err, size_t err_cap) {
    if (err && err_cap) {
        err[0] = 0;
    }
    if (!url || strncmp(url, "https://", 8) != 0) {
        copy_str(err, err_cap, "url must start with https://");
        return false;
    }
    const char* rest = url + 8;
    if (*rest == 0 || *rest == '/') {
        copy_str(err, err_cap, "url is missing a host");
        return false;
    }
    const char* slash = strchr(rest, '/');
    const char* host_end = slash ? slash : rest + strlen(rest);
    if (memchr(rest, '@', (size_t)(host_end - rest))) {
        copy_str(err, err_cap, "url must not contain userinfo");
        return false;
    }
    const char* colon = 0;
    for (const char* p = rest; p < host_end; ++p) {
        if (*p == ':') {
            colon = p;
        }
    }
    uint16_t parsed_port = 443;
    const char* name_end = host_end;
    if (colon) {
        name_end = colon;
        int value = 0;
        if (colon + 1 >= host_end) {
            copy_str(err, err_cap, "url has an empty port");
            return false;
        }
        for (const char* p = colon + 1; p < host_end; ++p) {
            if (*p < '0' || *p > '9' || value > 6553) {
                copy_str(err, err_cap, "url has a bad port");
                return false;
            }
            value = value * 10 + (*p - '0');
        }
        if (value <= 0 || value > 65535) {
            copy_str(err, err_cap, "url has a bad port");
            return false;
        }
        parsed_port = (uint16_t)value;
    }
    size_t name_len = (size_t)(name_end - rest);
    if (name_len == 0 || name_len + 1 > host_cap) {
        copy_str(err, err_cap, "url host does not fit");
        return false;
    }
    memcpy(host, rest, name_len);
    host[name_len] = 0;
    if (!slash) {
        copy_str(path, path_cap, "/");
    } else if (strlen(slash) + 1 > path_cap) {
        copy_str(err, err_cap, "url path does not fit");
        return false;
    } else {
        copy_str(path, path_cap, slash);
    }
    if (port) {
        *port = parsed_port;
    }
    (void)snprintf;
    return true;
}
