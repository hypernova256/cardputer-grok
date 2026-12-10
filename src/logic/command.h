// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

enum class CommandKind {
    NotCommand,
    Grok,
    Bot,
    Voice,
    Click,
    Sent,
    Reply,
    VolSet,
    VolUp,
    VolDown,
    VolQuery,
    Clear,
    Help,
    Status,
    Cancel,
    Unknown
};

struct Command {
    CommandKind kind;
    bool on;
    int volume;  // for VolSet
    char error[48];
};

// A line that does not start with '/' is NotCommand (it is a task or a chat).
Command command_parse(const char* line);
