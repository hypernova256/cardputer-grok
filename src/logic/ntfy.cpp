// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "ntfy.h"

#include "buf.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

static int hex4(const char* p) {
    int v = 0;
    for (int i = 0; i < 4; ++i) {
        char c = p[i];
        int d = c >= '0' && c <= '9'   ? c - '0'
                : c >= 'a' && c <= 'f' ? c - 'a' + 10
                : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                       : -1;
        if (d < 0) {
            return -1;
        }
        v = v * 16 + d;
    }
    return v;
}

static size_t put_utf8(char* dst, unsigned cp) {
    if (cp < 0x80) {
        dst[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        dst[0] = (char)(0xC0 | (cp >> 6));
        dst[1] = (char)(0x80 | (cp & 63));
        return 2;
    }
    if (cp < 0x10000) {
        dst[0] = (char)(0xE0 | (cp >> 12));
        dst[1] = (char)(0x80 | ((cp >> 6) & 63));
        dst[2] = (char)(0x80 | (cp & 63));
        return 3;
    }
    dst[0] = (char)(0xF0 | (cp >> 18));
    dst[1] = (char)(0x80 | ((cp >> 12) & 63));
    dst[2] = (char)(0x80 | ((cp >> 6) & 63));
    dst[3] = (char)(0x80 | (cp & 63));
    return 4;
}

// Decodes the JSON string that starts at the opening quote. Stops at the
// closing quote, at the end of cut input, or when dst is full but keeps
// scanning. Returns the position after the string.
static const char* json_str_at(const char* p, char* dst, size_t cap) {
    size_t o = 0;
    bool room = true;
    ++p;
    while (*p && *p != '"') {
        char out[4];
        size_t n = 1;
        if (*p != '\\') {
            out[0] = *p++;
        } else {
            char e = p[1];
            if (!e) {
                ++p;
                break;
            }
            p += 2;
            if (e == 'u') {
                int cp = hex4(p);
                if (cp < 0) {
                    break;
                }
                p += 4;
                if (cp >= 0xD800 && cp < 0xDC00) {
                    int low = p[0] == '\\' && p[1] == 'u' ? hex4(p + 2) : -1;
                    if (low < 0xDC00 || low > 0xDFFF) {
                        break;
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    p += 6;
                }
                n = put_utf8(out, (unsigned)cp);
            } else {
                out[0] = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r'
                       : e == 'b' ? '\b' : e == 'f' ? '\f' : e;
            }
        }
        room = room && o + n < cap;
        if (dst && room) {
            memcpy(dst + o, out, n);
            o += n;
        }
    }
    if (dst && cap) {
        dst[o] = 0;
    }
    return *p == '"' ? p + 1 : p + strlen(p);
}

// Finds a string member of the outermost object in JSON that was cut short.
// ArduinoJson reports IncompleteInput and discards the string it was reading,
// which is the one that matters here.
static bool cut_json_str(const char* json, const char* key, char* dst, size_t cap) {
    dst[0] = 0;
    int depth = 0;
    bool want_key = false;
    const char* p = json;
    while (*p) {
        char c = *p;
        if (c == '"') {
            char name[16];
            bool is_key = depth == 1 && want_key;
            p = json_str_at(p, is_key ? name : 0, is_key ? sizeof name : 0);
            want_key = false;
            if (!is_key || strcmp(name, key) != 0) {
                continue;
            }
            while (*p == ' ' || *p == ':') {
                ++p;
            }
            if (*p != '"') {
                return false;
            }
            json_str_at(p, dst, cap);
            return true;
        }
        if (c == '{' || c == '[') {
            ++depth;
            want_key = c == '{';
        } else if (c == '}' || c == ']') {
            --depth;
        } else if (c == ',') {
            want_key = true;
        }
        ++p;
    }
    return false;
}

NtfyKind ntfy_parse_line(const char* line, NtfyNote* out) {
    if (out) {
        memset(out, 0, sizeof *out);
        out->kind = NtfyKind::Ignore;
    }
    if (!line || !out || !line[0]) {
        return NtfyKind::Ignore;
    }
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, line);
    // NoMemory: the line is parsed while TLS is open, when heap is shortest.
    if (err == DeserializationError::IncompleteInput || err == DeserializationError::NoMemory) {
        char event[12];
        if (cut_json_str(line, "event", event, sizeof event) && strcmp(event, "message") == 0 &&
            cut_json_str(line, "message", out->body, sizeof out->body)) {
            cut_json_str(line, "id", out->ntfy_id, sizeof out->ntfy_id);
            out->kind = NtfyKind::Message;
            return out->kind;
        }
    }
    if (err) {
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
        copy_clipped(out->text, sizeof out->text, body);
        out->kind = ReplyKind::Plain;
        return out->kind;
    }
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, body);
    if ((err == DeserializationError::IncompleteInput || err == DeserializationError::NoMemory) &&
        cut_json_str(body, "id", out->id, sizeof out->id)) {
        // Room for the dots after the longest text the body can hold.
        char text[kNtfyBodyChars + 4];
        if (cut_json_str(body, "text", text, kNtfyBodyChars)) {
            if (err == DeserializationError::IncompleteInput) {
                size_t n = strlen(text);
                while (n > 0 && ((unsigned char)text[n - 1] & 0xC0) == 0x80) {
                    --n;
                }
                if (n > 0 && (unsigned char)text[n - 1] >= 0xC0) {
                    --n;
                }
                memcpy(text + n, "...", 4);
            }
            copy_clipped(out->text, sizeof out->text, text);
        }
        out->has_id = out->id[0] != 0;
        out->kind = ReplyKind::Json;
        return out->kind;
    }
    if (err || !doc.is<JsonObject>()) {
        copy_clipped(out->text, sizeof out->text, body);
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
        copy_clipped(out->text, sizeof out->text, text);
    } else {
        copy_clipped(out->text, sizeof out->text, body);
    }
    out->kind = ReplyKind::Json;
    return out->kind;
}

void ntfy_inbox_init(NtfyInbox* in) {
    memset(in, 0, sizeof *in);
}

void ntfy_inbox_sent(NtfyInbox* in, const char* id) {
    seen_ids_check(&in->sent, id);
}

const char* ntfy_inbox_since(const NtfyInbox* in) {
    if (in->cursor[0]) {
        return in->cursor;
    }
    // "latest" is one note. Once a reply can be waiting, a second one behind
    // it would be missed, so read the whole cache.
    return in->anchored || in->sent.count > 0 ? "all" : "latest";
}

bool ntfy_inbox_accept(NtfyInbox* in, const NtfyNote& note, ReplyBody* out) {
    if (seen_ids_check(&in->seen, note.ntfy_id)) {
        return false;
    }
    if (note.ntfy_id[0]) {
        copy_str(in->cursor, sizeof in->cursor, note.ntfy_id);
    }
    if (reply_parse(note.body, out) == ReplyKind::Empty) {
        return false;
    }
    return in->anchored || (out->has_id && seen_ids_has(&in->sent, out->id));
}

void ntfy_inbox_polled(NtfyInbox* in) {
    in->anchored = true;
}

void ntfy_lines_init(NtfyLines* b) {
    b->len = 0;
}

void ntfy_lines_write(NtfyLines* b, const uint8_t* p, size_t n,
                      void (*fn)(const char* line, void* ctx), void* ctx) {
    for (size_t i = 0; i < n; ++i) {
        char c = (char)p[i];
        if (c == '\n') {
            b->data[b->len] = 0;
            fn(b->data, ctx);
            b->len = 0;
        } else if (b->len + 1 < sizeof b->data) {
            b->data[b->len++] = c;
        }
    }
}
