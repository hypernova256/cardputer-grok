// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#pragma once

#include "budget.h"

#include <stddef.h>
#include <stdint.h>

enum class TaskState : uint8_t { Empty, Pending, Done };

struct Task {
    TaskState state;
    char id[8];
    char preview[28];
};

enum class TaskMatch { None, Matched, Unmatched };

struct TaskReply {
    bool has_id;
    const char* id;
    const char* text;
};

int tasks_pending(const Task* tasks, int count);
int tasks_add(Task* tasks, int count, const char* id, const char* text);
int tasks_find(const Task* tasks, int count, const char* id);
void tasks_clear(Task* tasks, int index);
int tasks_oldest_pending(const Task* tasks, int count);

// JSON replies match on id. Plain text matches only when one task is pending,
// because guessing among several would attach the reply to the wrong task.
TaskMatch tasks_match(Task* tasks, int count, const TaskReply& reply, int* index);

void format_request_id(uint32_t n, char out[8]);
bool build_task_json(char* dst, size_t cap, const char* id, const char* text);
