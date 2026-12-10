// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "stt_event.h"

#include "buf.h"

#include <ArduinoJson.h>
#include <string.h>

SttKind stt_parse_event(const char* json, SttEvent* out) {
    if (out) {
        memset(out, 0, sizeof *out);
        out->kind = SttKind::Ignore;
    }
    if (!json || !out) {
        return SttKind::Ignore;
    }
    JsonDocument doc;
    if (deserializeJson(doc, json)) {
        copy_str(out->message, sizeof out->message, "bad stt event");
        out->kind = SttKind::Error;
        return out->kind;
    }
    const char* type = doc["type"] | "";
    if (strcmp(type, "transcript.created") == 0) {
        out->kind = SttKind::Ready;
        return out->kind;
    }
    if (strcmp(type, "transcript.partial") == 0 || strcmp(type, "transcript.done") == 0) {
        copy_str(out->text, sizeof out->text, doc["text"] | "");
        out->is_final = doc["is_final"] | false;
        out->speech_final = doc["speech_final"] | false;
        out->kind = strcmp(type, "transcript.done") == 0 ? SttKind::Done : SttKind::Partial;
        return out->kind;
    }
    if (strcmp(type, "error") == 0) {
        copy_str(out->message, sizeof out->message, doc["message"] | "stt error");
        out->kind = SttKind::Error;
        return out->kind;
    }
    return SttKind::Ignore;
}
