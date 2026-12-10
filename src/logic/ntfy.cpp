// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "ntfy.h"

#include "buf.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

NtfyKind ntfy_parse_line(const char* line, NtfyNote* out) {
    if (out) {
        memset(out, 0, sizeof *out);
        out->kind = NtfyKind::Ignore;
    }
    if (!line || !out || !line[0]) {
        return NtfyKind::Ignore;
    }
    JsonDocument doc;
    if (deserializeJson(doc, line)) {
        out->kind = NtfyKind::Malformed;
        return out->kind;
    }
    const char* event = doc["event"] | "";
    if (strcmp(event, "message") != 0) {
        return NtfyKind::Ignore;
    }
    copy_str(out->ntfy_id, sizeof out->ntfy_id, doc["id"] | "");
    copy_str(out->body, sizeof out->body, doc["message"] | "");
    out->kind = NtfyKind::Message;
    return out->kind;
}

bool ntfy_poll_path(char* dst, size_t cap, const char* topic, const char* since) {
    if (!dst || cap < 8 || !topic || !topic[0]) {
        return false;
    }
    if (!since || !since[0]) {
        since = "latest";
    }
    for (const char* p = since; *p; ++p) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    int n = snprintf(dst, cap, "/%s/json?poll=1&since=%s", topic, since);
    return n > 0 && (size_t)n < cap;
}

ReplyKind reply_parse(const char* body, ReplyBody* out) {
    if (out) {
        memset(out, 0, sizeof *out);
        out->kind = ReplyKind::Empty;
    }
    if (!body || !out) {
        return ReplyKind::Empty;
    }
    while (*body == ' ' || *body == '\t' || *body == '\n' || *body == '\r') {
        ++body;
    }
    if (!*body) {
        return ReplyKind::Empty;
    }
    if (body[0] != '{') {
        copy_str(out->text, sizeof out->text, body);
        out->kind = ReplyKind::Plain;
        return out->kind;
    }
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc.is<JsonObject>()) {
        copy_str(out->text, sizeof out->text, body);
        out->kind = ReplyKind::Plain;
        return out->kind;
    }
    const char* id = doc["id"] | "";
    const char* text = doc["text"] | "";
    if (id[0]) {
        copy_str(out->id, sizeof out->id, id);
        out->has_id = out->id[0] != 0;
    }
    if (text[0]) {
        copy_str(out->text, sizeof out->text, text);
    } else {
        copy_str(out->text, sizeof out->text, body);
    }
    out->kind = ReplyKind::Json;
    return out->kind;
}
