// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "tasks.h"

#include "buf.h"

#include <stdio.h>
#include <string.h>

int tasks_pending(const Task* tasks, int count) {
    int n = 0;
    for (int i = 0; i < count; ++i) {
        if (tasks[i].state == TaskState::Pending) {
            ++n;
        }
    }
    return n;
}

int tasks_add(Task* tasks, int count, const char* id, const char* text, bool chat) {
    if (!id || !id[0]) {
        return -1;
    }
    for (int i = 0; i < count; ++i) {
        if (tasks[i].state == TaskState::Empty) {
            memset(&tasks[i], 0, sizeof tasks[i]);
            tasks[i].state = TaskState::Pending;
            tasks[i].chat = chat;
            copy_str(tasks[i].id, sizeof tasks[i].id, id);
            const char* src = text ? text : "";
            size_t w = 0;
            for (; src[w] && w + 1 < sizeof tasks[i].preview; ++w) {
                char c = src[w];
                tasks[i].preview[w] = (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
            }
            tasks[i].preview[w] = 0;
            return i;
        }
    }
    return -1;
}

int tasks_find(const Task* tasks, int count, const char* id) {
    if (!id) {
        return -1;
    }
    for (int i = 0; i < count; ++i) {
        if (tasks[i].state == TaskState::Pending && strcmp(tasks[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

void tasks_clear(Task* tasks, int index) {
    if (index >= 0) {
        memset(&tasks[index], 0, sizeof tasks[index]);
    }
}

int tasks_oldest_pending(const Task* tasks, int count) {
    for (int i = 0; i < count; ++i) {
        if (tasks[i].state == TaskState::Pending) {
            return i;
        }
    }
    return -1;
}

TaskMatch tasks_match(Task* tasks, int count, const TaskReply& reply, int* index) {
    if (index) {
        *index = -1;
    }
    if (reply.has_id && reply.id && reply.id[0]) {
        int found = tasks_find(tasks, count, reply.id);
        if (found < 0) {
            return TaskMatch::Unmatched;
        }
        tasks[found].state = TaskState::Done;
        if (index) {
            *index = found;
        }
        return TaskMatch::Matched;
    }
    if (tasks_pending(tasks, count) == 1) {
        int found = tasks_oldest_pending(tasks, count);
        tasks[found].state = TaskState::Done;
        if (index) {
            *index = found;
        }
        return TaskMatch::Matched;
    }
    return TaskMatch::Unmatched;
}

void format_request_id(uint32_t n, char out[8]) {
    static const char* hex = "0123456789abcdef";
    n &= 0xFFFFu;
    if (n == 0) {
        n = 1;
    }
    out[0] = hex[(n >> 12) & 0xF];
    out[1] = hex[(n >> 8) & 0xF];
    out[2] = hex[(n >> 4) & 0xF];
    out[3] = hex[n & 0xF];
    out[4] = 0;
}

bool build_webhook_json(char* dst, size_t cap, const char* id, const char* kind, const char* text,
                        const WebhookTurn* ctx, int nctx) {
    Buf b;
    buf_init(&b, dst, cap);
    buf_adds(&b, "{\"id\":");
    buf_add_json_str(&b, id ? id : "");
    buf_adds(&b, ",\"kind\":");
    buf_add_json_str(&b, kind && kind[0] ? kind : "task");
    buf_adds(&b, ",\"text\":");
    buf_add_json_str(&b, text ? text : "");
    buf_adds(&b, ",\"source\":\"cardputer\"");
    if (ctx && nctx > 0) {
        buf_adds(&b, ",\"context\":[");
        for (int i = 0; i < nctx; ++i) {
            if (i) {
                buf_add(&b, ',');
            }
            buf_adds(&b, "{\"role\":");
            buf_add_json_str(&b, ctx[i].role ? ctx[i].role : "user");
            buf_adds(&b, ",\"content\":");
            buf_add_json_str(&b, ctx[i].content ? ctx[i].content : "");
            buf_add(&b, '}');
        }
        buf_add(&b, ']');
    }
    buf_add(&b, '}');
    return b.ok;
}

bool build_task_json(char* dst, size_t cap, const char* id, const char* text) {
    return build_webhook_json(dst, cap, id, "task", text, 0, 0);
}
