// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "command.h"

#include "buf.h"

#include <ctype.h>
#include <string.h>

static const char* skip_space(const char* s) {
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    return s;
}

static void lower_copy(char* dst, size_t cap, const char* src, const char** rest) {
    size_t i = 0;
    while (*src && *src != ' ' && *src != '\t' && i + 1 < cap) {
        dst[i++] = (char)tolower((unsigned char)*src);
        ++src;
    }
    dst[i] = 0;
    *rest = src;
}

static bool parse_on_off(const char* arg, bool* on, bool* present) {
    arg = skip_space(arg);
    *present = arg[0] != 0;
    if (!*present) {
        return true;
    }
    char word[8];
    const char* rest = arg;
    lower_copy(word, sizeof word, arg, &rest);
    rest = skip_space(rest);
    if (*rest) {
        return false;
    }
    if (strcmp(word, "on") == 0) {
        *on = true;
        return true;
    }
    if (strcmp(word, "off") == 0) {
        *on = false;
        return true;
    }
    return false;
}

Command command_parse(const char* line) {
    Command cmd{};
    cmd.kind = CommandKind::NotCommand;
    if (!line) {
        return cmd;
    }
    line = skip_space(line);
    if (line[0] != '/') {
        return cmd;
    }
    char word[16];
    const char* rest = line + 1;
    lower_copy(word, sizeof word, rest, &rest);
    rest = skip_space(rest);
    cmd.kind = CommandKind::Unknown;

    if (strcmp(word, "grok") == 0) cmd.kind = CommandKind::Grok;
    else if (strcmp(word, "bot") == 0) cmd.kind = CommandKind::Bot;
    else if (strcmp(word, "clear") == 0) cmd.kind = CommandKind::Clear;
    else if (strcmp(word, "help") == 0) cmd.kind = CommandKind::Help;
    else if (strcmp(word, "status") == 0) cmd.kind = CommandKind::Status;
    else if (strcmp(word, "cancel") == 0) cmd.kind = CommandKind::Cancel;
    else if (strcmp(word, "voice") == 0) cmd.kind = CommandKind::Voice;
    else if (strcmp(word, "click") == 0) cmd.kind = CommandKind::Click;
    else if (strcmp(word, "sent") == 0) cmd.kind = CommandKind::Sent;
    else if (strcmp(word, "reply") == 0) cmd.kind = CommandKind::Reply;
    else if (strcmp(word, "vol") == 0) cmd.kind = CommandKind::VolQuery;

    bool needs_nothing = cmd.kind == CommandKind::Grok || cmd.kind == CommandKind::Bot ||
                         cmd.kind == CommandKind::Clear || cmd.kind == CommandKind::Help ||
                         cmd.kind == CommandKind::Status || cmd.kind == CommandKind::Cancel;
    if (needs_nothing) {
        if (*rest) {
            cmd.kind = CommandKind::Unknown;
            copy_str(cmd.error, sizeof cmd.error, "that command takes no argument");
        }
        return cmd;
    }
    if (cmd.kind == CommandKind::Voice || cmd.kind == CommandKind::Click ||
        cmd.kind == CommandKind::Sent || cmd.kind == CommandKind::Reply) {
        bool present = false;
        if (!parse_on_off(rest, &cmd.on, &present)) {
            cmd.kind = CommandKind::Unknown;
            copy_str(cmd.error, sizeof cmd.error, "use on or off");
            return cmd;
        }
        // No argument toggles. The firmware treats `on == false &&` a flag.
        // `present` is stashed in volume: 1 means an explicit on/off.
        cmd.volume = present ? 1 : 0;
        return cmd;
    }
    if (cmd.kind == CommandKind::VolQuery) {
        if (!*rest) {
            return cmd;
        }
        char arg[8];
        const char* after = rest;
        lower_copy(arg, sizeof arg, rest, &after);
        after = skip_space(after);
        if (*after) {
            cmd.kind = CommandKind::Unknown;
            copy_str(cmd.error, sizeof cmd.error, "use /vol 0-10, up, or down");
            return cmd;
        }
        if (strcmp(arg, "up") == 0) {
            cmd.kind = CommandKind::VolUp;
            return cmd;
        }
        if (strcmp(arg, "down") == 0) {
            cmd.kind = CommandKind::VolDown;
            return cmd;
        }
        if (arg[0] >= '0' && arg[0] <= '9' && arg[1] == 0) {
            cmd.kind = CommandKind::VolSet;
            cmd.volume = arg[0] - '0';
            return cmd;
        }
        if (strcmp(arg, "10") == 0) {
            cmd.kind = CommandKind::VolSet;
            cmd.volume = 10;
            return cmd;
        }
        cmd.kind = CommandKind::Unknown;
        copy_str(cmd.error, sizeof cmd.error, "use /vol 0-10, up, or down");
    }
    if (cmd.kind == CommandKind::Unknown && !cmd.error[0]) {
        copy_str(cmd.error, sizeof cmd.error, "unknown command");
    }
    return cmd;
}
