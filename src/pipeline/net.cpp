// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256
//
// One TLS connection at a time. The ESP32-S3FN8 has no PSRAM. A second
// handshake (ntfy while chat is open, TTS while STT is open) can drop the
// heap through what mbedTLS needs and reset the chip. Jobs are queued.
// Certificate checks use the ESP-IDF root bundle. setInsecure is never called.
//
// ntfy is short HTTPS polls (poll=1), not the open JSON stream. A long-lived
// chunked response is the first thing that stalls on this Wi-Fi stack, and a
// stall looks the same as a bot that is still working. Polls run only while
// a task is pending. The gap is 15 seconds so an anonymous ntfy.sh visitor
// stays under the published refill of one request per 5 seconds. HTTP 429
// doubles that gap, up to two minutes.

#include "net.h"

#include "budget.h"
#include "buf.h"
#include "ca_bundle.h"
#include "chat_body.h"
#include "tasks.h"
#include "chunked.h"
#include "http_head.h"
#include "line_buf.h"
#include "ntfy.h"
#include "redact.h"
#include "sse.h"
#include "stt_event.h"
#include "url.h"
#include "wav.h"
#include "ws_frame.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_system.h>
#include <atomic>
#include <string.h>

static AppConfig s_cfg;
static SemaphoreHandle_t s_mu;
static QueueHandle_t s_jobs;

static std::atomic<bool> s_wifi{false};
static std::atomic<bool> s_wifi_busy{false};
static std::atomic<int> s_rssi{-127};
static std::atomic<uint32_t> s_heap_free{0};
static std::atomic<uint32_t> s_heap_min{0};
static std::atomic<bool> s_busy{false};
static std::atomic<int> s_pending{0};
static std::atomic<bool> s_stt_finish{false};
static std::atomic<bool> s_stt_cancel{false};
static std::atomic<bool> s_stt_ready{false};
static std::atomic<bool> s_stt_clipped{false};
static std::atomic<bool> s_tts_cancel{false};
static std::atomic<bool> s_thinking{false};

enum class JobType : uint8_t { Task = 1, Chat = 2, Stt = 3, Tts = 4 };

struct Job {
    JobType type;
    char id[8];
    char text[kReplyChars];
};

static int16_t s_mic[kMicRingSamples];
static size_t s_mic_head = 0;
static size_t s_mic_tail = 0;
static size_t s_mic_count = 0;

static uint8_t s_pcm[kPcmQueueBytes];
static size_t s_pcm_head = 0;
static size_t s_pcm_tail = 0;
static size_t s_pcm_count = 0;

static char s_chat_ring[512];
static int s_chat_r = 0;
static int s_chat_w = 0;
static int s_chat_n = 0;
static bool s_chat_done = false;

static char s_stt_partial[kMaxTaskText + 1];
static char s_stt_final[kMaxTaskText + 1];
static bool s_stt_final_ready = false;

static NetReply s_replies[kMaxPending];
static int s_reply_n = 0;
static char s_hook_id[8];
static int s_hook_code = 0;
static bool s_hook_fresh = false;
static char s_error[96];
static bool s_error_fresh = false;

static NtfyInbox s_inbox;
static NtfyLines s_ntfy_lines;
static char s_chat_ids[kMaxPending][8];
static int s_chat_id_n = 0;
// ntfy.sh refills one anonymous request per 5 seconds (burst 60).
// 15 seconds is a third of that sustained rate. See docs.ntfy.sh/publish.
static uint32_t s_poll_ms = 15000;
static bool s_ntfy_backoff = false;

static void remember_chat_id(const char* id) {
    if (!id || !id[0]) {
        return;
    }
    for (int i = 0; i < s_chat_id_n; ++i) {
        if (strcmp(s_chat_ids[i], id) == 0) {
            return;
        }
    }
    if (s_chat_id_n >= kMaxPending) {
        memmove(s_chat_ids[0], s_chat_ids[1], sizeof s_chat_ids[0] * (s_chat_id_n - 1));
        --s_chat_id_n;
    }
    copy_str(s_chat_ids[s_chat_id_n], sizeof s_chat_ids[0], id);
    ++s_chat_id_n;
}

static void hist_push(const char* role, const char* text);

static bool consume_chat_id(const char* id) {
    if (!id) {
        return false;
    }
    for (int i = 0; i < s_chat_id_n; ++i) {
        if (strcmp(s_chat_ids[i], id) == 0) {
            memmove(s_chat_ids[i], s_chat_ids[i + 1], sizeof s_chat_ids[0] * (s_chat_id_n - i - 1));
            --s_chat_id_n;
            return true;
        }
    }
    return false;
}

static void scrub(char* text) {
    const char* secrets[8];
    int n = 0;
    if (s_cfg.xai_api_key[0]) secrets[n++] = s_cfg.xai_api_key;
    if (s_cfg.webhook_header_value[0]) secrets[n++] = s_cfg.webhook_header_value;
    if (s_cfg.ntfy_token[0]) secrets[n++] = s_cfg.ntfy_token;
    for (int i = 0; i < s_cfg.wifi_count && n < 8; ++i) {
        if (s_cfg.wifi[i].password[0]) secrets[n++] = s_cfg.wifi[i].password;
    }
    redact_text(text, secrets, n);
}

static void post_error(const char* msg) {
    char buf[96];
    copy_str(buf, sizeof buf, msg ? msg : "error");
    scrub(buf);
    Serial.printf("err %s\n", buf);
    if (!s_mu) {
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(s_error, sizeof s_error, buf);
    s_error_fresh = true;
    xSemaphoreGive(s_mu);
}

static void note_heap(const char* tag) {
    uint32_t free_heap = ESP.getFreeHeap();
    uint32_t min_heap = ESP.getMinFreeHeap();
    s_heap_free = free_heap;
    s_heap_min = min_heap;
    Serial.printf("heap %s free=%u min=%u\n", tag, free_heap, min_heap);
}

static bool heap_ok() {
    uint32_t free_heap = ESP.getFreeHeap();
    s_heap_free = free_heap;
    s_heap_min = ESP.getMinFreeHeap();
    if (free_heap < (uint32_t)kMinFreeHeapForTls) {
        post_error("low heap, skipped tls");
        return false;
    }
    return true;
}

static WiFiClientSecure& tls() {
    static WiFiClientSecure client;
    static bool ready = false;
    if (!ready) {
        client.setHandshakeTimeout(12);  // seconds, like setTimeout
        client.setTimeout(8);
        // Validates against the ESP-IDF root bundle. Never setInsecure.
        // Setting the bundle rebuilds an index, so do it once per boot.
        client.setCACertBundle(kEspCaBundle);
        ready = true;
        (void)kEspCaBundleLen;
    }
    return client;
}

static bool header_name_ok(const char* name) {
    if (!name || !name[0] || strlen(name) > 40) {
        return false;
    }
    for (const char* p = name; *p; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c <= 32 || c == ':' || c >= 127) {
            return false;
        }
    }
    return true;
}

static bool header_value_ok(const char* value) {
    if (!value) {
        return false;
    }
    for (const char* p = value; *p; ++p) {
        if (*p == '\r' || *p == '\n') {
            return false;
        }
    }
    return true;
}

struct BodyOut {
    void (*fn)(const uint8_t* data, size_t n, void* ctx);
    void* ctx;
    bool stop;
};

static int read_byte(WiFiClientSecure& client, uint32_t deadline) {
    while (!client.available()) {
        if (!client.connected()) {
            return -2;
        }
        if ((int32_t)(millis() - deadline) >= 0) {
            return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return client.read();
}

static void feed_body(BodyOut* out, const uint8_t* data, size_t n) {
    if (!out->stop && n && out->fn) {
        out->fn(data, n, out->ctx);
    }
}

static bool read_body(WiFiClientSecure& client, const HttpHead& head, BodyOut* out,
                      uint32_t idle_ms) {
    uint32_t deadline = millis() + idle_ms;
    if (head.chunked) {
        ChunkedDec dec;
        chunked_init(&dec);
        uint8_t raw[128];
        size_t raw_n = 0;
        while (!dec.done && !dec.error && !out->stop) {
            if (raw_n < sizeof raw) {
                int c = read_byte(client, deadline);
                if (c == -2 && raw_n == 0) {
                    break;
                }
                if (c >= 0) {
                    raw[raw_n++] = (uint8_t)c;
                    deadline = millis() + idle_ms;
                } else if (c == -1 && raw_n == 0) {
                    return false;
                }
            }
            size_t off = 0;
            while (off < raw_n && !dec.done && !dec.error) {
                uint8_t decoded[128];
                size_t used = 0;
                size_t produced =
                    chunked_feed(&dec, raw + off, raw_n - off, decoded, sizeof decoded, &used);
                if (used == 0 && produced == 0) {
                    break;
                }
                off += used;
                if (produced) {
                    feed_body(out, decoded, produced);
                }
            }
            if (off > 0) {
                memmove(raw, raw + off, raw_n - off);
                raw_n -= off;
            } else if (raw_n == sizeof raw) {
                return false;
            }
            if (dec.error) {
                return false;
            }
        }
        return !dec.error;
    }
    int left = head.content_length;
    uint8_t buf[128];
    while (!out->stop) {
        if (left == 0) {
            return true;
        }
        int c = read_byte(client, deadline);
        if (c == -2) {
            return left < 0;
        }
        if (c < 0) {
            return false;
        }
        deadline = millis() + idle_ms;
        size_t n = 0;
        buf[n++] = (uint8_t)c;
        if (left > 0) {
            --left;
        }
        while (n < sizeof buf && client.available() && left != 0) {
            int more = client.read();
            if (more < 0) {
                break;
            }
            buf[n++] = (uint8_t)more;
            if (left > 0) {
                --left;
            }
        }
        feed_body(out, buf, n);
    }
    return true;
}

static int https_call(const char* method, const char* url, const char* content_type,
                      const char* header_name, const char* header_value, const char* bearer,
                      const char* body, BodyOut* out, uint32_t idle_ms, char* err, size_t err_cap) {
    char host[96];
    char path[192];
    uint16_t port = 443;
    if (!url_split(url, host, sizeof host, path, sizeof path, &port, err, err_cap)) {
        return 0;
    }
    if (!heap_ok()) {
        copy_str(err, err_cap, "low heap");
        return 0;
    }
    note_heap("tls-before");
    WiFiClientSecure& client = tls();
    client.stop();
    if (!client.connect(host, port)) {
        copy_str(err, err_cap, "tls connect failed");
        note_heap("tls-fail");
        return 0;
    }
    client.print(method);
    client.print(' ');
    client.print(path);
    client.print(" HTTP/1.1\r\nHost: ");
    client.print(host);
    if (port != 443) {
        client.print(':');
        client.print(port);
    }
    client.print("\r\nUser-Agent: cardputer-grok/");
    client.print(kFirmwareVersion);
    client.print("\r\nConnection: close\r\n");
    if (bearer && bearer[0]) {
        client.print("Authorization: Bearer ");
        client.print(bearer);
        client.print("\r\n");
    }
    if (header_name && header_name[0] && header_value) {
        client.print(header_name);
        client.print(": ");
        client.print(header_value);
        client.print("\r\n");
    }
    if (content_type && content_type[0]) {
        client.print("Content-Type: ");
        client.print(content_type);
        client.print("\r\n");
    }
    size_t body_len = body ? strlen(body) : 0;
    if (body_len) {
        client.print("Content-Length: ");
        client.print((unsigned)body_len);
        client.print("\r\n");
    }
    client.print("\r\n");
    if (body_len) {
        client.write(reinterpret_cast<const uint8_t*>(body), body_len);
    }

    char header[1600];
    size_t hlen = 0;
    uint32_t deadline = millis() + 12000;
    bool found = false;
    while (hlen + 1 < sizeof header) {
        int c = read_byte(client, deadline);
        if (c < 0) {
            break;
        }
        header[hlen++] = (char)c;
        header[hlen] = 0;
        if (hlen >= 4 && memcmp(header + hlen - 4, "\r\n\r\n", 4) == 0) {
            found = true;
            break;
        }
    }
    if (!found) {
        client.stop();
        copy_str(err, err_cap, "no http response");
        note_heap("tls-after");
        return 0;
    }
    HttpHead head;
    if (!http_parse_headers(header, &head)) {
        client.stop();
        copy_str(err, err_cap, "bad http status");
        note_heap("tls-after");
        return 0;
    }
    if (out) {
        if (!read_body(client, head, out, idle_ms) && head.status >= 200 && head.status < 300) {
            copy_str(err, err_cap, "body cut short");
        }
    }
    client.stop();
    note_heap("tls-after");
    return head.status;
}

static void connect_wifi() {
    s_wifi_busy = true;
    s_wifi = false;
    if (s_cfg.wifi_count <= 0) {
        s_wifi_busy = false;
        post_error("add wifi to config.json");
        return;
    }
    WiFi.mode(WIFI_STA);
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.disconnect(false);
    for (int i = 0; i < s_cfg.wifi_count; ++i) {
        Serial.printf("wifi try %d/%d\n", i + 1, s_cfg.wifi_count);
        WiFi.begin(s_cfg.wifi[i].ssid, s_cfg.wifi[i].password);
        uint32_t start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (WiFi.status() == WL_CONNECTED) {
            s_wifi = true;
            s_rssi = WiFi.RSSI();
            Serial.printf("wifi up rssi %d\n", (int)s_rssi.load());
            s_wifi_busy = false;
            note_heap("wifi");
            return;
        }
        WiFi.disconnect(false);
    }
    s_wifi_busy = false;
    post_error("wifi failed");
}

static void join_url(char* dst, size_t cap, const char* base, const char* path) {
    snprintf(dst, cap, "%s%s", base, path);
}

static void dispatch_note(const NtfyNote& note) {
    ReplyBody body;
    if (!ntfy_inbox_accept(&s_inbox, note, &body)) {
        return;
    }
    if (body.has_id && consume_chat_id(body.id)) {
        hist_push("assistant", body.text);
    }
    // The cursor has already moved past this note, so dropping it here would
    // lose it. The main loop empties the queue every pass.
    uint32_t start = millis();
    for (;;) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
        bool room = s_reply_n < kMaxPending;
        if (room) {
            NetReply& slot = s_replies[s_reply_n++];
            memset(&slot, 0, sizeof slot);
            slot.has_id = body.has_id;
            copy_str(slot.id, sizeof slot.id, body.id);
            copy_str(slot.text, sizeof slot.text, body.text);
        }
        xSemaphoreGive(s_mu);
        if (room || millis() - start > 2000) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void ntfy_on_line(const char* line, void*) {
    NtfyNote note;
    if (ntfy_parse_line(line, &note) == NtfyKind::Message) {
        dispatch_note(note);
    }
}

static void ntfy_on_body(const uint8_t* data, size_t n, void*) {
    ntfy_lines_write(&s_ntfy_lines, data, n, ntfy_on_line, 0);
}

struct Acc {
    char data[1400];
    size_t len;
};

static void acc_add(const uint8_t* data, size_t n, void* ctx) {
    Acc* acc = static_cast<Acc*>(ctx);
    size_t room = sizeof acc->data - 1 - acc->len;
    size_t take = n < room ? n : room;
    if (take) {
        memcpy(acc->data + acc->len, data, take);
        acc->len += take;
        acc->data[acc->len] = 0;
    }
}

static int poll_ntfy(bool quiet) {
    if (!s_cfg.ntfy_base_url[0] || !s_cfg.ntfy_topic[0]) {
        return 0;
    }
    char path[96];
    if (!ntfy_poll_path(path, sizeof path, s_cfg.ntfy_topic, ntfy_inbox_since(&s_inbox))) {
        post_error("bad ntfy topic");
        return 0;
    }
    char url[240];
    join_url(url, sizeof url, s_cfg.ntfy_base_url, path);
    ntfy_lines_init(&s_ntfy_lines);
    BodyOut out{ntfy_on_body, 0, false};
    char err[64];
    err[0] = 0;
    int status = https_call("GET", url, 0, 0, 0, s_cfg.ntfy_token, 0, &out, 8000, err, sizeof err);
    if (status == 429) {
        return 429;
    }
    if (status == 0) {
        if (!quiet) {
            post_error(err[0] ? err : "ntfy failed");
        }
        return status;
    }
    if (status == 401 || status == 403) {
        post_error("ntfy auth failed");
        return status;
    }
    if (status < 200 || status >= 300) {
        post_error("ntfy http error");
        return status;
    }
    // A body that was cut short has not shown every old note yet. The next
    // poll carries on from the cursor.
    if (!err[0] && !s_inbox.anchored) {
        ntfy_inbox_polled(&s_inbox);
        Serial.println("ntfy anchored");
    }
    s_rssi = WiFi.RSSI();
    return status;
}

static void note_ntfy_status(int status) {
    if (status == 429) {
        uint32_t next = s_poll_ms * 2;
        if (next < 30000) {
            next = 30000;
        }
        if (next > 120000) {
            next = 120000;
        }
        s_poll_ms = next;
        Serial.printf("ntfy 429, next poll %u ms\n", (unsigned)s_poll_ms);
        if (!s_ntfy_backoff) {
            post_error("ntfy busy, backing off");
            s_ntfy_backoff = true;
        }
        return;
    }
    if (status >= 200 && status < 300) {
        s_poll_ms = 15000;
        s_ntfy_backoff = false;
    }
}

struct ChatAcc {
    LineBuf lines;
    char answer[kHistoryChars];
    size_t answer_len;
    bool saw_done;
};

static void chat_on_line(const char* line, void* ctx) {
    ChatAcc* chat = static_cast<ChatAcc*>(ctx);
    SseEvent ev;
    SseKind kind = sse_feed_line(line, &ev);
    if (kind == SseKind::Reasoning) {
        s_thinking = true;
        return;
    }
    if (kind == SseKind::Content) {
        s_thinking = false;
        for (const char* p = ev.text; *p; ++p) {
            if (chat->answer_len + 1 < sizeof chat->answer) {
                chat->answer[chat->answer_len++] = *p;
                chat->answer[chat->answer_len] = 0;
            }
            xSemaphoreTake(s_mu, portMAX_DELAY);
            if (s_chat_n < (int)sizeof s_chat_ring) {
                s_chat_ring[s_chat_w] = *p;
                s_chat_w = (s_chat_w + 1) % (int)sizeof s_chat_ring;
                ++s_chat_n;
            }
            xSemaphoreGive(s_mu);
        }
        return;
    }
    if (kind == SseKind::Done) {
        chat->saw_done = true;
    } else if (kind == SseKind::Error) {
        post_error(ev.text);
        chat->saw_done = true;
    }
}

static void chat_on_body(const uint8_t* data, size_t n, void* ctx) {
    ChatAcc* chat = static_cast<ChatAcc*>(ctx);
    line_buf_write(&chat->lines, data, n, chat_on_line, chat);
}

struct HistTurn {
    char role[12];
    char text[kHistoryChars];
};

static HistTurn s_hist[kHistoryTurns * 2];
static int s_hist_n = 0;

static void hist_push(const char* role, const char* text) {
    if (s_hist_n >= kHistoryTurns * 2) {
        memmove(&s_hist[0], &s_hist[1], sizeof(HistTurn) * (s_hist_n - 1));
        --s_hist_n;
    }
    copy_str(s_hist[s_hist_n].role, sizeof s_hist[s_hist_n].role, role);
    copy_str(s_hist[s_hist_n].text, sizeof s_hist[s_hist_n].text, text);
    ++s_hist_n;
}

static void do_chat(const Job& job) {
    if (!s_cfg.xai_api_key[0]) {
        post_error("api mode needs an xAI API key");
        return;
    }
    ChatTurn turns[kHistoryTurns * 2 + 1];
    int n = 0;
    for (int i = 0; i < s_hist_n; ++i) {
        turns[n].role = s_hist[i].role;
        turns[n].content = s_hist[i].text;
        ++n;
    }
    turns[n].role = "user";
    turns[n].content = job.text;
    ++n;
    static char body[2800];
    const char* system = "You are Grok on a 40-column handheld. Answer in one or two short sentences.";
    if (!build_chat_body(body, sizeof body, s_cfg.model, system, turns, n, kChatMaxTokens)) {
        post_error("chat request too big");
        return;
    }
    hist_push("user", job.text);
    ChatAcc acc;
    memset(&acc, 0, sizeof acc);
    line_buf_init(&acc.lines);
    BodyOut out{chat_on_body, &acc, false};
    char err[64];
    int status = https_call("POST", "https://api.x.ai/v1/chat/completions", "application/json", 0, 0,
                            s_cfg.xai_api_key, body, &out, 25000, err, sizeof err);
    s_thinking = false;
    if (status == 0) {
        post_error(err[0] ? err : "chat failed");
    } else if (status < 200 || status >= 300) {
        char msg[48];
        snprintf(msg, sizeof msg, "chat http %d", status);
        post_error(msg);
    } else if (acc.answer[0]) {
        hist_push("assistant", acc.answer);
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_chat_done = true;
    xSemaphoreGive(s_mu);
}

static void do_account_chat(const Job& job);

static void do_webhook(const Job& job) {
    if (!s_cfg.webhook_url[0]) {
        post_error("add webhook_url");
        return;
    }
    if (!header_name_ok(s_cfg.webhook_header_name) || !header_value_ok(s_cfg.webhook_header_value)) {
        post_error("bad webhook header");
        return;
    }
    char body[480];
    if (!build_task_json(body, sizeof body, job.id, job.text)) {
        post_error("task too long");
        return;
    }
    Acc acc;
    acc.len = 0;
    acc.data[0] = 0;
    BodyOut out{acc_add, &acc, false};
    char err[64];
    ntfy_inbox_sent(&s_inbox, job.id);
    int status = https_call("POST", s_cfg.webhook_url, "application/json", s_cfg.webhook_header_name,
                            s_cfg.webhook_header_value, 0, body, &out, 12000, err, sizeof err);
    if (status == 0) {
        post_error(err[0] ? err : "webhook failed");
        status = 0;
    } else if (status != 200) {
        scrub(acc.data);
        Serial.printf("webhook http %d\n", status);
        char msg[48];
        snprintf(msg, sizeof msg, "webhook http %d", status);
        post_error(msg);
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(s_hook_id, sizeof s_hook_id, job.id);
    s_hook_code = status;
    s_hook_fresh = true;
    xSemaphoreGive(s_mu);
}

static void do_account_chat(const Job& job) {
    if (!s_cfg.webhook_url[0]) {
        post_error("add webhook_url");
        return;
    }
    if (!header_name_ok(s_cfg.webhook_header_name) || !header_value_ok(s_cfg.webhook_header_value)) {
        post_error("bad webhook header");
        return;
    }
    WebhookTurn ctx[4];
    int nctx = 0;
    int start = s_hist_n > 4 ? s_hist_n - 4 : 0;
    for (int i = start; i < s_hist_n && nctx < 4; ++i) {
        ctx[nctx].role = s_hist[i].role;
        ctx[nctx].content = s_hist[i].text;
        ++nctx;
    }
    static char body[1800];
    if (!build_webhook_json(body, sizeof body, job.id, "chat", job.text, ctx, nctx)) {
        post_error("chat request too big");
        return;
    }
    Acc acc;
    acc.len = 0;
    acc.data[0] = 0;
    BodyOut out{acc_add, &acc, false};
    char err[64];
    ntfy_inbox_sent(&s_inbox, job.id);
    int status = https_call("POST", s_cfg.webhook_url, "application/json", s_cfg.webhook_header_name,
                            s_cfg.webhook_header_value, 0, body, &out, 12000, err, sizeof err);
    if (status == 200) {
        hist_push("user", job.text);
        remember_chat_id(job.id);
    } else if (status == 0) {
        post_error(err[0] ? err : "webhook failed");
    } else {
        char msg[48];
        snprintf(msg, sizeof msg, "webhook http %d", status);
        post_error(msg);
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(s_hook_id, sizeof s_hook_id, job.id);
    s_hook_code = status;
    s_hook_fresh = true;
    xSemaphoreGive(s_mu);
}

static void ws_base64(const uint8_t* in, size_t n, char* out, size_t cap) {
    static const char* alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;
    for (size_t i = 0; i < n && o + 4 < cap; i += 3) {
        unsigned v = (unsigned)in[i] << 16;
        if (i + 1 < n) v |= (unsigned)in[i + 1] << 8;
        if (i + 2 < n) v |= in[i + 2];
        out[o++] = alphabet[(v >> 18) & 63];
        out[o++] = alphabet[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? alphabet[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? alphabet[v & 63] : '=';
    }
    out[o] = 0;
}

static bool ws_send(WiFiClientSecure& client, uint8_t opcode, const void* data, size_t len) {
    uint8_t mask[4];
    uint32_t r = esp_random();
    memcpy(mask, &r, 4);
    static uint8_t frame[2048];
    size_t n = ws_client_frame(opcode, static_cast<const uint8_t*>(data), len, mask, frame, sizeof frame);
    if (!n) {
        return false;
    }
    return client.write(frame, n) == n;
}

static void set_partial(const char* text) {
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(s_stt_partial, sizeof s_stt_partial, text ? text : "");
    xSemaphoreGive(s_mu);
}

static size_t mic_pop(int16_t* dst, size_t max_n) {
    xSemaphoreTake(s_mu, portMAX_DELAY);
    size_t n = 0;
    while (n < max_n && s_mic_count) {
        dst[n++] = s_mic[s_mic_tail];
        s_mic_tail = (s_mic_tail + 1) % kMicRingSamples;
        --s_mic_count;
    }
    xSemaphoreGive(s_mu);
    return n;
}

static void do_stt() {
    s_stt_ready = false;
    // Do not clear s_stt_finish here. The key may already have been released
    // while this job was waiting behind another TLS call.
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_stt_final_ready = false;
    s_stt_partial[0] = 0;
    xSemaphoreGive(s_mu);
    if (s_stt_cancel.load()) {
        s_stt_cancel = false;
        return;
    }
    if (!s_cfg.xai_api_key[0]) {
        post_error("voice needs an xAI API key");
        return;
    }
    char language[12];
    copy_str(language, sizeof language, s_cfg.stt_language[0] ? s_cfg.stt_language : "en");
    char path[160];
    snprintf(path, sizeof path,
             "/v1/stt?model=grok-voice-transcribe-2.0&sample_rate=%d&encoding=pcm"
             "&interim_results=true&language=%s",
             kMicRateHz, language);
    if (!heap_ok()) {
        return;
    }
    note_heap("stt-before");
    WiFiClientSecure& client = tls();
    client.stop();
    if (!client.connect("api.x.ai", 443)) {
        post_error("stt connect failed");
        note_heap("stt-fail");
        return;
    }
    uint8_t nonce[16];
    for (int i = 0; i < 16; ++i) {
        nonce[i] = (uint8_t)(esp_random() & 0xFF);
    }
    char key[32];
    ws_base64(nonce, 16, key, sizeof key);
    client.print("GET ");
    client.print(path);
    client.print(" HTTP/1.1\r\nHost: api.x.ai\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n");
    client.print("Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: ");
    client.print(key);
    client.print("\r\nAuthorization: Bearer ");
    client.print(s_cfg.xai_api_key);
    client.print("\r\n\r\n");

    char header[700];
    size_t hlen = 0;
    uint32_t deadline = millis() + 12000;
    bool found = false;
    while (hlen + 1 < sizeof header) {
        int c = read_byte(client, deadline);
        if (c < 0) break;
        header[hlen++] = (char)c;
        header[hlen] = 0;
        if (hlen >= 4 && memcmp(header + hlen - 4, "\r\n\r\n", 4) == 0) {
            found = true;
            break;
        }
    }
    HttpHead head;
    if (!found || !http_parse_headers(header, &head) || head.status != 101) {
        client.stop();
        post_error("stt upgrade failed");
        note_heap("stt-fail");
        return;
    }

    WsRx rx;
    ws_rx_init(&rx);
    uint8_t sock[700];
    size_t sock_n = 0;
    bool created = false;
    bool sent_done = false;
    bool finished = false;
    char final_text[kMaxTaskText + 1];
    final_text[0] = 0;
    uint32_t started = millis();
    uint32_t idle_deadline = millis() + 8000;

    while (!finished && !s_stt_cancel.load()) {
        if (millis() - started > 20000) {
            s_stt_finish = true;
        }
        while (client.available() && sock_n + 1 < sizeof sock) {
            int c = client.read();
            if (c < 0) break;
            sock[sock_n++] = (uint8_t)c;
            idle_deadline = millis() + 8000;
        }
        while (sock_n > 0) {
            size_t used = 0;
            WsFeed feed = ws_rx_feed(&rx, sock, sock_n, &used);
            if (used == 0 && feed == WsFeed::NeedMore) {
                break;
            }
            if (used > 0) {
                memmove(sock, sock + used, sock_n - used);
                sock_n -= used;
            }
            if (feed == WsFeed::NeedMore) {
                break;
            }
            uint8_t opcode = rx.opcode;
            bool overflow = rx.overflow;
            SttEvent ev;
            SttKind kind = SttKind::Ignore;
            uint8_t ping[32];
            size_t ping_len = 0;
            if (opcode == 0x1 && feed == WsFeed::Frame && !overflow) {
                kind = stt_parse_event(reinterpret_cast<char*>(rx.payload), &ev);
            } else if (opcode == 0x9 && rx.have <= sizeof ping) {
                ping_len = rx.have;
                memcpy(ping, rx.payload, ping_len);
            }
            ws_rx_init(&rx);
            if (feed == WsFeed::Error || overflow) {
                post_error("stt frame error");
                finished = true;
                break;
            }
            if (opcode == 0x9) {
                ws_send(client, 0xA, ping, ping_len);
                continue;
            }
            if (opcode == 0x8) {
                finished = true;
                break;
            }
            if (opcode != 0x1) {
                continue;
            }
            if (kind == SttKind::Ready) {
                created = true;
                s_stt_ready = true;
            } else if (kind == SttKind::Partial) {
                set_partial(ev.text);
                if (ev.speech_final && ev.text[0]) {
                    copy_str(final_text, sizeof final_text, ev.text);
                }
            } else if (kind == SttKind::Done) {
                if (ev.text[0]) {
                    copy_str(final_text, sizeof final_text, ev.text);
                }
                finished = true;
            } else if (kind == SttKind::Error) {
                post_error(ev.message[0] ? ev.message : "stt error");
                finished = true;
            }
        }
        if (finished) {
            break;
        }
        if (!created) {
            if ((int32_t)(millis() - idle_deadline) >= 0) {
                post_error("stt timeout");
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (!sent_done) {
            int16_t samples[800];
            size_t want = 800;
            size_t n = mic_pop(samples, want);
            bool release = s_stt_finish.load();
            if (n == want || (release && n > 0)) {
                // Live audio is sent in ~50 ms blocks. A short pre-connect
                // backlog is drained as fast as the socket accepts so the
                // 1 second ring does not have to hold the whole handshake.
                if (!ws_send(client, 0x2, samples, n * sizeof(int16_t))) {
                    post_error("stt send failed");
                    break;
                }
            } else if (release && n == 0) {
                const char* msg = "{\"type\":\"audio.done\"}";
                if (!ws_send(client, 0x1, msg, strlen(msg))) {
                    post_error("stt send failed");
                    break;
                }
                sent_done = true;
                idle_deadline = millis() + 8000;
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        } else if ((int32_t)(millis() - idle_deadline) >= 0) {
            post_error("stt no transcript");
            break;
        } else if (!client.connected() && !client.available()) {
            break;
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    client.stop();
    s_stt_ready = false;
    s_stt_cancel = false;
    s_stt_finish = false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mic_head = s_mic_tail = s_mic_count = 0;
    if (final_text[0]) {
        copy_str(s_stt_final, sizeof s_stt_final, final_text);
        s_stt_final_ready = true;
    } else if (!s_error_fresh) {
        copy_str(s_error, sizeof s_error, "no speech");
        s_error_fresh = true;
    }
    xSemaphoreGive(s_mu);
    note_heap("stt-after");
}

static void pcm_clear() {
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_pcm_head = s_pcm_tail = s_pcm_count = 0;
    xSemaphoreGive(s_mu);
}

static void pcm_write(const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        uint32_t wait = millis();
        while (s_pcm_count >= kPcmQueueBytes) {
            if (s_tts_cancel.load() || millis() - wait > 400) {
                return;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        xSemaphoreTake(s_mu, portMAX_DELAY);
        if (s_pcm_count < kPcmQueueBytes) {
            s_pcm[s_pcm_head] = data[i];
            s_pcm_head = (s_pcm_head + 1) % kPcmQueueBytes;
            ++s_pcm_count;
        }
        xSemaphoreGive(s_mu);
    }
}

struct TtsPlay {
    uint8_t lead[128];
    size_t lead_n;
    bool decided;
    size_t skip;
    uint8_t odd;
    bool have_odd;
};

static void tts_on_body(const uint8_t* data, size_t n, void* ctx) {
    if (s_tts_cancel.load()) {
        return;
    }
    TtsPlay* play = static_cast<TtsPlay*>(ctx);
    const uint8_t* p = data;
    size_t left = n;
    if (!play->decided) {
        size_t room = sizeof play->lead - play->lead_n;
        size_t take = left < room ? left : room;
        memcpy(play->lead + play->lead_n, p, take);
        play->lead_n += take;
        p += take;
        left -= take;
        WavInfo info = wav_peek(play->lead, play->lead_n);
        if (info.kind == WavPeek::NeedMore && play->lead_n < sizeof play->lead) {
            return;
        }
        play->decided = true;
        play->skip = info.kind == WavPeek::Pcm ? info.offset : 0;
        if (play->skip > play->lead_n) {
            play->skip = play->lead_n;
        }
        if (play->lead_n > play->skip) {
            tts_on_body(play->lead + play->skip, play->lead_n - play->skip, play);
        }
    }
    size_t i = 0;
    if (play->have_odd && left) {
        uint8_t pair[2] = {play->odd, p[0]};
        pcm_write(pair, 2);
        play->have_odd = false;
        i = 1;
    }
    size_t even = (left - i) & ~((size_t)1);
    if (even) {
        pcm_write(p + i, even);
    }
    if (((left - i) & 1) && i + even < left) {
        play->odd = p[i + even];
        play->have_odd = true;
    }
}

static void do_tts(const Job& job) {
#if CARDPUTER_GROK_ENABLE_TTS
    if (!s_cfg.xai_api_key[0]) {
        post_error("voice needs an xAI API key");
        return;
    }
    if (!job.text[0]) {
        return;
    }
    s_tts_cancel = false;
    pcm_clear();
    const char* voice = s_cfg.tts_voice[0] ? s_cfg.tts_voice : "eve";
    const char* language = s_cfg.tts_language[0] ? s_cfg.tts_language : "en";
    static char body[700];
    Buf b;
    buf_init(&b, body, sizeof body);
    buf_adds(&b, "{\"text\":");
    buf_add_json_str(&b, job.text);
    buf_adds(&b, ",\"voice_id\":");
    buf_add_json_str(&b, voice);
    buf_adds(&b, ",\"language\":");
    buf_add_json_str(&b, language);
    // Headerless 16-bit little-endian PCM. An MP3 would need a decoder in
    // RAM at the same time as TLS. PCM plays as it arrives, then TLS closes.
    buf_adds(&b, ",\"output_format\":{\"codec\":\"pcm\",\"sample_rate\":16000}}");
    if (!b.ok) {
        post_error("tts text too long");
        return;
    }
    TtsPlay play;
    memset(&play, 0, sizeof play);
    BodyOut out{tts_on_body, &play, false};
    char err[64];
    int status = https_call("POST", "https://api.x.ai/v1/tts", "application/json", 0, 0,
                            s_cfg.xai_api_key, body, &out, 20000, err, sizeof err);
    if (s_tts_cancel.load()) {
        pcm_clear();
        s_tts_cancel = false;
        return;
    }
    if (status == 0) {
        post_error(err[0] ? err : "tts failed");
    } else if (status < 200 || status >= 300) {
        char msg[40];
        snprintf(msg, sizeof msg, "tts http %d", status);
        post_error(msg);
    }
#else
    (void)job;
    post_error("tts not in this build");
#endif
}

static void net_task(void*) {
    note_heap("net-start");
    connect_wifi();
    ntfy_inbox_init(&s_inbox);
    uint32_t last_poll = 0;
    if (s_wifi.load()) {
        note_ntfy_status(poll_ntfy(true));
        last_poll = millis();
    }
    for (;;) {
        if (WiFi.status() != WL_CONNECTED) {
            s_wifi = false;
            connect_wifi();
            if (!s_wifi.load()) {
                vTaskDelay(pdMS_TO_TICKS(3000));
                continue;
            }
        } else {
            s_wifi = true;
        }
        Job job;
        if (xQueueReceive(s_jobs, &job, 0) == pdTRUE) {
            s_busy = true;
            if (job.type == JobType::Task) do_webhook(job);
            else if (job.type == JobType::Chat) {
                if (s_cfg.link_mode == LinkMode::Api) do_chat(job);
                else do_account_chat(job);
            }
            else if (job.type == JobType::Stt) do_stt();
            else if (job.type == JobType::Tts) do_tts(job);
            s_busy = false;
            continue;
        }
        // Nothing is waiting, but the first poll failed or Wi-Fi came up late.
        // Try again slowly: each try holds up the job queue.
        bool waiting = s_pending.load() > 0;
        bool unanchored = !s_inbox.anchored && s_cfg.ntfy_topic[0];
        uint32_t gap = waiting || s_poll_ms > 60000 ? s_poll_ms : 60000;
        if ((waiting || unanchored) && s_wifi.load() && millis() - last_poll > gap) {
            s_busy = true;
            note_ntfy_status(poll_ntfy(!waiting));
            s_busy = false;
            last_poll = millis();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static bool enqueue(JobType type, const char* id, const char* text) {
    if (!s_jobs) {
        return false;
    }
    Job job{};
    job.type = type;
    if (id) copy_str(job.id, sizeof job.id, id);
    if (text) copy_str(job.text, sizeof job.text, text);
    return xQueueSend(s_jobs, &job, 0) == pdTRUE;
}

void net_start(const AppConfig* cfg) {
    if (cfg) {
        s_cfg = *cfg;
    }
    s_mu = xSemaphoreCreateMutex();
    s_jobs = xQueueCreate(4, sizeof(Job));
    xTaskCreatePinnedToCore(net_task, "net", 16384, 0, 1, 0, 0);
}

void net_set_pending(int pending) { s_pending = pending; }
bool net_wifi_up() { return s_wifi.load(); }
bool net_wifi_busy() { return s_wifi_busy.load(); }
int net_rssi() { return s_rssi.load(); }
uint32_t net_heap_free() { return s_heap_free.load(); }
uint32_t net_heap_min() { return s_heap_min.load(); }
bool net_busy() { return s_busy.load(); }

bool net_has_api_key() { return s_cfg.xai_api_key[0] != 0; }
bool net_account_mode() { return s_cfg.link_mode != LinkMode::Api; }

bool net_submit_task(const char* id, const char* text) { return enqueue(JobType::Task, id, text); }
bool net_submit_chat(const char* id, const char* text) { return enqueue(JobType::Chat, id, text); }

bool net_begin_stt() {
    s_stt_cancel = false;
    s_stt_finish = false;
    s_stt_ready = false;
    s_stt_clipped = false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    s_mic_head = s_mic_tail = s_mic_count = 0;
    s_stt_final_ready = false;
    s_stt_partial[0] = 0;
    xSemaphoreGive(s_mu);
    return enqueue(JobType::Stt, 0, 0);
}

void net_push_mic(const int16_t* samples, size_t count) {
    if (!s_mu || !samples) {
        return;
    }
    xSemaphoreTake(s_mu, portMAX_DELAY);
    for (size_t i = 0; i < count; ++i) {
        if (s_mic_count == kMicRingSamples) {
            s_mic_tail = (s_mic_tail + 1) % kMicRingSamples;
            --s_mic_count;
            s_stt_clipped = true;
        }
        s_mic[s_mic_head] = samples[i];
        s_mic_head = (s_mic_head + 1) % kMicRingSamples;
        ++s_mic_count;
    }
    xSemaphoreGive(s_mu);
}

void net_finish_stt() { s_stt_finish = true; }
void net_cancel_stt() { s_stt_cancel = true; s_stt_finish = true; }
bool net_stt_ready() { return s_stt_ready.load(); }
bool net_stt_clipped() { return s_stt_clipped.load(); }

void net_stt_partial(char* dst, size_t cap) {
    if (!dst || cap == 0) return;
    dst[0] = 0;
    if (!s_mu) return;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    copy_str(dst, cap, s_stt_partial);
    xSemaphoreGive(s_mu);
}

bool net_take_stt(char* dst, size_t cap) {
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool ready = s_stt_final_ready;
    if (ready) {
        copy_str(dst, cap, s_stt_final);
        s_stt_final_ready = false;
    }
    xSemaphoreGive(s_mu);
    return ready;
}

bool net_submit_tts(const char* text) { return enqueue(JobType::Tts, 0, text); }
void net_cancel_tts() {
    s_tts_cancel = true;
    pcm_clear();
}

size_t net_take_pcm(int16_t* dst, size_t max_samples) {
    if (!s_mu || !dst || max_samples == 0) return 0;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    size_t bytes = max_samples * 2;
    if (bytes > s_pcm_count) {
        bytes = s_pcm_count & ~((size_t)1);
    }
    size_t n = 0;
    size_t left = bytes;
    while (left >= 2) {
        uint8_t pair[2];
        pair[0] = s_pcm[s_pcm_tail];
        s_pcm_tail = (s_pcm_tail + 1) % kPcmQueueBytes;
        pair[1] = s_pcm[s_pcm_tail];
        s_pcm_tail = (s_pcm_tail + 1) % kPcmQueueBytes;
        s_pcm_count -= 2;
        left -= 2;
        memcpy(&dst[n], pair, 2);
        ++n;
    }
    xSemaphoreGive(s_mu);
    return n;
}

bool net_pcm_waiting() {
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool waiting = s_pcm_count >= 2;
    xSemaphoreGive(s_mu);
    return waiting;
}

bool net_take_reply(NetReply* out) {
    if (!out || !s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool got = false;
    if (s_reply_n > 0) {
        *out = s_replies[0];
        memmove(&s_replies[0], &s_replies[1], sizeof(NetReply) * (s_reply_n - 1));
        --s_reply_n;
        got = true;
    }
    xSemaphoreGive(s_mu);
    return got;
}

bool net_take_webhook(char* id, size_t id_cap, int* http_status) {
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool got = s_hook_fresh;
    if (got) {
        copy_str(id, id_cap, s_hook_id);
        if (http_status) *http_status = s_hook_code;
        s_hook_fresh = false;
    }
    xSemaphoreGive(s_mu);
    return got;
}

bool net_take_error(char* dst, size_t cap) {
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool got = s_error_fresh;
    if (got) {
        copy_str(dst, cap, s_error);
        s_error_fresh = false;
    }
    xSemaphoreGive(s_mu);
    return got;
}

int net_read_chat(char* dst, int cap) {
    if (!dst || cap <= 1 || !s_mu) return 0;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    int n = 0;
    while (n + 1 < cap && s_chat_n > 0) {
        dst[n++] = s_chat_ring[s_chat_r];
        s_chat_r = (s_chat_r + 1) % (int)sizeof s_chat_ring;
        --s_chat_n;
    }
    dst[n] = 0;
    xSemaphoreGive(s_mu);
    return n;
}

bool net_take_chat_done() {
    if (!s_mu) return false;
    xSemaphoreTake(s_mu, portMAX_DELAY);
    bool got = s_chat_done;
    s_chat_done = false;
    xSemaphoreGive(s_mu);
    return got;
}

bool net_thinking() { return s_thinking.load(); }
