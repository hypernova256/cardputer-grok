// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "sse.h"

#include "buf.h"

#include <ArduinoJson.h>
#include <string.h>

static const char* data_payload(const char* line) {
    if (strncmp(line, "data:", 5) != 0) {
        return 0;
    }
    const char* p = line + 5;
    if (*p == ' ') {
        ++p;
    }
    return p;
}

SseKind sse_feed_line(const char* line, SseEvent* out) {
    if (out) {
        out->kind = SseKind::Ignore;
        out->text[0] = 0;
    }
    if (!line || !out) {
        return SseKind::Ignore;
    }
    if (line[0] == 0 || line[0] == ':' || strncmp(line, "event:", 6) == 0) {
        return SseKind::Ignore;
    }
    const char* payload = data_payload(line);
    if (!payload) {
        // A bare JSON object is accepted so unit tests can skip the prefix.
        if (line[0] == '{') {
            payload = line;
        } else {
            return SseKind::Ignore;
        }
    }
    if (strcmp(payload, "[DONE]") == 0) {
        out->kind = SseKind::Done;
        return out->kind;
    }
    JsonDocument doc;
    if (deserializeJson(doc, payload)) {
        return SseKind::Ignore;
    }
    const char* type = doc["type"] | "";
    if (strcmp(type, "response.completed") == 0) {
        out->kind = SseKind::Done;
        return out->kind;
    }
    if (strcmp(type, "response.output_text.delta") == 0) {
        copy_str(out->text, sizeof out->text, doc["delta"] | "");
        out->kind = out->text[0] ? SseKind::Content : SseKind::Ignore;
        return out->kind;
    }
    if (doc["error"].is<JsonObject>()) {
        copy_str(out->text, sizeof out->text, doc["error"]["message"] | "request failed");
        out->kind = SseKind::Error;
        return out->kind;
    }
    JsonVariant delta = doc["choices"][0]["delta"];
    if (!delta.is<JsonObject>()) {
        return SseKind::Ignore;
    }
    const char* content = delta["content"] | "";
    const char* reasoning = delta["reasoning_content"] | "";
    if (content[0]) {
        copy_str(out->text, sizeof out->text, content);
        out->kind = SseKind::Content;
        return out->kind;
    }
    if (reasoning[0]) {
        // Reasoning is not shown. The screen is 40 columns and the summary
        // is not the answer. The caller can flip the status note to "think".
        copy_str(out->text, sizeof out->text, reasoning);
        out->kind = SseKind::Reasoning;
        return out->kind;
    }
    const char* finish = doc["choices"][0]["finish_reason"] | "";
    if (finish[0] && strcmp(finish, "null") != 0) {
        out->kind = SseKind::Done;
        return out->kind;
    }
    return SseKind::Ignore;
}
