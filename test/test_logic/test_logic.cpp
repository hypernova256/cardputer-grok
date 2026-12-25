#include <unity.h>

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "buf.h"
#include "chat_body.h"
#include "chunked.h"
#include "command.h"
#include "config_parse.h"
#include "http_head.h"
#include "budget.h"
#include "line_buf.h"
#include "ntfy.h"
#include "redact.h"
#include "screen_text.h"
#include "seen_ids.h"
#include "sse.h"
#include "stt_event.h"
#include "tasks.h"
#include "url.h"
#include "wav.h"
#include "ws_frame.h"

void setUp(void) {}
void tearDown(void) {}

static void test_budget(void) {
    TEST_ASSERT_EQUAL_INT(32000, kMicRingSamples * (int)sizeof(int16_t));
    TEST_ASSERT_TRUE(kPcmQueueBytes <= 8192);
    TEST_ASSERT_TRUE(kMicRingSamples * (int)sizeof(int16_t) <= 32 * 1024);
}

static void test_json_escape(void) {
    char buf[256];
    TEST_ASSERT_TRUE(build_task_json(buf, sizeof buf, "ab12", "say \"hi\"\n"));
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":\"ab12\",\"kind\":\"task\",\"text\":\"say \\\"hi\\\"\\n\",\"source\":\"cardputer\"}", buf);
    TEST_ASSERT_FALSE(build_task_json(buf, 8, "ab12", "too long"));
    WebhookTurn ctx[1] = {{"user", "earlier"}};
    TEST_ASSERT_TRUE(build_webhook_json(buf, sizeof buf, "ab12", "chat", "now", ctx, 1));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"kind\":\"chat\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"role\":\"user\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"content\":\"earlier\""));
}

static void test_chat_body(void) {
    ChatTurn turns[1] = {{"user", "hello \"world\""}};
    char buf[256];
    TEST_ASSERT_TRUE(build_chat_body(buf, sizeof buf, "grok-4.7", "be brief", turns, 1, 100));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"model\":\"grok-4.7\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"stream\":true"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "hello \\\"world\\\""));
}

static void test_url(void) {
    char host[64];
    char path[64];
    uint16_t port = 0;
    char err[64];
    TEST_ASSERT_TRUE(url_split("https://api.x.ai/v1/tts", host, sizeof host, path, sizeof path,
                               &port, err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("api.x.ai", host);
    TEST_ASSERT_EQUAL_STRING("/v1/tts", path);
    TEST_ASSERT_EQUAL_UINT16(443, port);
    TEST_ASSERT_TRUE(url_split("https://ntfy.example.com:8443/cardputer", host, sizeof host, path,
                               sizeof path, &port, err, sizeof err));
    TEST_ASSERT_EQUAL_STRING("ntfy.example.com", host);
    TEST_ASSERT_EQUAL_STRING("/cardputer", path);
    TEST_ASSERT_EQUAL_UINT16(8443, port);
    TEST_ASSERT_FALSE(url_split("http://example.com/x", host, sizeof host, path, sizeof path,
                                &port, err, sizeof err));
    TEST_ASSERT_FALSE(url_split("https://user:secret@example.com/x", host, sizeof host, path,
                                sizeof path, &port, err, sizeof err));
}

static void test_headers_and_chunked(void) {
    HttpHead head;
    const char* block =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Transfer-Encoding: chunked\r\n"
        "\r\n";
    TEST_ASSERT_TRUE(http_parse_headers(block, &head));
    TEST_ASSERT_EQUAL_INT(200, head.status);
    TEST_ASSERT_TRUE(head.chunked);
    TEST_ASSERT_EQUAL_INT(-1, head.content_length);

    const char* sized =
        "HTTP/1.1 401 Unauthorized\r\n"
        "Content-Length: 12\r\n"
        "\r\n";
    TEST_ASSERT_TRUE(http_parse_headers(sized, &head));
    TEST_ASSERT_EQUAL_INT(401, head.status);
    TEST_ASSERT_EQUAL_INT(12, head.content_length);
    TEST_ASSERT_FALSE(head.chunked);

    const uint8_t raw[] = "5\r\nhello\r\n0\r\n\r\n";
    ChunkedDec dec;
    chunked_init(&dec);
    uint8_t out[16];
    size_t consumed = 0;
    size_t n = chunked_feed(&dec, raw, sizeof raw - 1, out, sizeof out, &consumed);
    TEST_ASSERT_EQUAL_UINT(5, n);
    TEST_ASSERT_EQUAL_MEMORY("hello", out, 5);
    TEST_ASSERT_TRUE(dec.done);
    TEST_ASSERT_FALSE(dec.error);
}

static void test_lines(void) {
    LineBuf b;
    line_buf_init(&b);
    static char got[3][32];
    static int count;
    count = 0;
    auto on_line = [](const char* line, void* ctx) {
        (void)ctx;
        if (count < 3) {
            snprintf(got[count], sizeof got[count], "%s", line);
        }
        ++count;
    };
    const uint8_t* bytes = (const uint8_t*)"one\r\ntwo\nthr";
    line_buf_write(&b, bytes, strlen((const char*)bytes), on_line, 0);
    TEST_ASSERT_EQUAL_INT(2, count);
    TEST_ASSERT_EQUAL_STRING("one", got[0]);
    TEST_ASSERT_EQUAL_STRING("two", got[1]);
    const uint8_t* rest = (const uint8_t*)"ee\n";
    line_buf_write(&b, rest, 4, on_line, 0);
    TEST_ASSERT_EQUAL_INT(3, count);
    TEST_ASSERT_EQUAL_STRING("three", got[2]);
}

static void test_config_example(void) {
    FILE* f = fopen("config.example.json", "rb");
    TEST_ASSERT_NOT_NULL(f);
    char json[2048];
    size_t n = fread(json, 1, sizeof json - 1, f);
    fclose(f);
    json[n] = 0;
    AppConfig cfg;
    char err[80];
    TEST_ASSERT_TRUE(config_parse(json, &cfg, err, sizeof err));
    TEST_ASSERT_EQUAL_INT(2, cfg.wifi_count);
    TEST_ASSERT_EQUAL_STRING("home", cfg.wifi[0].ssid);
    TEST_ASSERT_EQUAL_STRING("grok-4.7", cfg.model);
    TEST_ASSERT_EQUAL_STRING("Authorization", cfg.webhook_header_name);
    TEST_ASSERT_EQUAL_INT((int)LinkMode::Account, (int)cfg.link_mode);
    TEST_ASSERT_EQUAL_STRING("https://ntfy.sh", cfg.ntfy_base_url);
    TEST_ASSERT_EQUAL_STRING("", cfg.ntfy_token);
    TEST_ASSERT_EQUAL_STRING("", cfg.xai_api_key);
    TEST_ASSERT_EQUAL_INT(6, cfg.volume);
    TEST_ASSERT_FALSE(cfg.speak_replies);
    TEST_ASSERT_TRUE(cfg.sent_chime);

    AudioPrefs prefs;
    audio_prefs_from_config(&cfg, &prefs);
    prefs.volume = 3;
    prefs.speak_replies = true;
    char formatted[160];
    TEST_ASSERT_TRUE(prefs_format(&prefs, formatted, sizeof formatted));
    AudioPrefs again;
    TEST_ASSERT_TRUE(prefs_parse(formatted, &again));
    TEST_ASSERT_EQUAL_INT(3, again.volume);
    TEST_ASSERT_TRUE(again.speak_replies);
    TEST_ASSERT_TRUE(again.sent_chime);

    TEST_ASSERT_FALSE(config_parse("{\"webhook_url\":\"http://insecure\"}", &cfg, err, sizeof err));
    TEST_ASSERT_NOT_NULL(strstr(err, "https://"));

    TEST_ASSERT_TRUE(config_parse("{}", &cfg, err, sizeof err));
    TEST_ASSERT_EQUAL_INT((int)LinkMode::Account, (int)cfg.link_mode);
    TEST_ASSERT_EQUAL_STRING("https://ntfy.sh", cfg.ntfy_base_url);
    TEST_ASSERT_EQUAL_STRING("", cfg.ntfy_token);

    TEST_ASSERT_TRUE(config_parse("{\"mode\":\"api\",\"ntfy_token\":\"tk_abc\"}", &cfg, err, sizeof err));
    TEST_ASSERT_EQUAL_INT((int)LinkMode::Api, (int)cfg.link_mode);
    TEST_ASSERT_EQUAL_STRING("tk_abc", cfg.ntfy_token);
    TEST_ASSERT_EQUAL_STRING("https://ntfy.sh", cfg.ntfy_base_url);

    TEST_ASSERT_FALSE(config_parse("{\"mode\":\"nope\"}", &cfg, err, sizeof err));
    TEST_ASSERT_NOT_NULL(strstr(err, "account or api"));
}

static void test_commands(void) {
    Command c = command_parse("check the deploy");
    TEST_ASSERT_EQUAL(CommandKind::NotCommand, c.kind);
    c = command_parse("  /bot");
    TEST_ASSERT_EQUAL(CommandKind::Bot, c.kind);
    c = command_parse("/Grok");
    TEST_ASSERT_EQUAL(CommandKind::Grok, c.kind);
    c = command_parse("/voice");
    TEST_ASSERT_EQUAL(CommandKind::Voice, c.kind);
    TEST_ASSERT_EQUAL_INT(0, c.volume);
    c = command_parse("/voice off");
    TEST_ASSERT_EQUAL(CommandKind::Voice, c.kind);
    TEST_ASSERT_FALSE(c.on);
    TEST_ASSERT_EQUAL_INT(1, c.volume);
    c = command_parse("/vol 10");
    TEST_ASSERT_EQUAL(CommandKind::VolSet, c.kind);
    TEST_ASSERT_EQUAL_INT(10, c.volume);
    c = command_parse("/vol up");
    TEST_ASSERT_EQUAL(CommandKind::VolUp, c.kind);
    c = command_parse("/vol down");
    TEST_ASSERT_EQUAL(CommandKind::VolDown, c.kind);
    c = command_parse("/vol");
    TEST_ASSERT_EQUAL(CommandKind::VolQuery, c.kind);
    c = command_parse("/nope");
    TEST_ASSERT_EQUAL(CommandKind::Unknown, c.kind);
    c = command_parse("/clear now");
    TEST_ASSERT_EQUAL(CommandKind::Unknown, c.kind);
    c = command_parse("/help");
    TEST_ASSERT_EQUAL(CommandKind::Help, c.kind);
    c = command_parse("/status");
    TEST_ASSERT_EQUAL(CommandKind::Status, c.kind);
    c = command_parse("/cancel");
    TEST_ASSERT_EQUAL(CommandKind::Cancel, c.kind);
    c = command_parse("/click on");
    TEST_ASSERT_EQUAL(CommandKind::Click, c.kind);
    TEST_ASSERT_TRUE(c.on);
    c = command_parse("/sent off");
    TEST_ASSERT_EQUAL(CommandKind::Sent, c.kind);
    TEST_ASSERT_FALSE(c.on);
    c = command_parse("/reply on");
    TEST_ASSERT_EQUAL(CommandKind::Reply, c.kind);
}

static void test_sse(void) {
    SseEvent ev;
    TEST_ASSERT_EQUAL(SseKind::Content, sse_feed_line(
        "data: {\"choices\":[{\"delta\":{\"content\":\"Hi\"}}]}", &ev));
    TEST_ASSERT_EQUAL_STRING("Hi", ev.text);
    TEST_ASSERT_EQUAL(SseKind::Reasoning,
                      sse_feed_line("data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"Think\"}}]}",
                                    &ev));
    TEST_ASSERT_EQUAL(SseKind::Done, sse_feed_line("data: [DONE]", &ev));
    TEST_ASSERT_EQUAL(SseKind::Ignore, sse_feed_line(": keep-alive", &ev));
    TEST_ASSERT_EQUAL(SseKind::Content,
                      sse_feed_line("data: {\"type\":\"response.output_text.delta\",\"delta\":\"Yo\"}",
                                    &ev));
    TEST_ASSERT_EQUAL_STRING("Yo", ev.text);
    TEST_ASSERT_EQUAL(SseKind::Done,
                      sse_feed_line("data: {\"type\":\"response.completed\"}", &ev));
    TEST_ASSERT_EQUAL(SseKind::Error,
                      sse_feed_line("data: {\"error\":{\"message\":\"bad key\"}}", &ev));
    TEST_ASSERT_EQUAL_STRING("bad key", ev.text);
}

static void test_stt(void) {
    SttEvent ev;
    TEST_ASSERT_EQUAL(SttKind::Ready, stt_parse_event("{\"type\":\"transcript.created\"}", &ev));
    TEST_ASSERT_EQUAL(SttKind::Partial,
                      stt_parse_event(
                          "{\"type\":\"transcript.partial\",\"text\":\"check mail\","
                          "\"is_final\":false,\"speech_final\":false}",
                          &ev));
    TEST_ASSERT_EQUAL_STRING("check mail", ev.text);
    TEST_ASSERT_FALSE(ev.is_final);
    TEST_ASSERT_EQUAL(SttKind::Done,
                      stt_parse_event("{\"type\":\"transcript.done\",\"text\":\"check mail\","
                                      "\"duration\":1.2}",
                                      &ev));
    TEST_ASSERT_EQUAL_STRING("check mail", ev.text);
    TEST_ASSERT_EQUAL(SttKind::Error,
                      stt_parse_event("{\"type\":\"error\",\"message\":\"closed\"}", &ev));
    TEST_ASSERT_EQUAL_STRING("closed", ev.message);
}

static void test_ntfy_and_reply(void) {
    NtfyNote note;
    TEST_ASSERT_EQUAL(NtfyKind::Ignore,
                      ntfy_parse_line("{\"id\":\"aa\",\"event\":\"keepalive\",\"topic\":\"t\"}", &note));
    const char* line =
        "{\"id\":\"msg1\",\"time\":1,\"event\":\"message\",\"topic\":\"cardputer\","
        "\"message\":\"{\\\"id\\\":\\\"ab12\\\",\\\"text\\\":\\\"standup at 10\\\"}\"}";
    TEST_ASSERT_EQUAL(NtfyKind::Message, ntfy_parse_line(line, &note));
    TEST_ASSERT_EQUAL_STRING("msg1", note.ntfy_id);
    ReplyBody reply;
    TEST_ASSERT_EQUAL(ReplyKind::Json, reply_parse(note.body, &reply));
    TEST_ASSERT_TRUE(reply.has_id);
    TEST_ASSERT_EQUAL_STRING("ab12", reply.id);
    TEST_ASSERT_EQUAL_STRING("standup at 10", reply.text);
    TEST_ASSERT_EQUAL(ReplyKind::Plain, reply_parse("plain answer", &reply));
    TEST_ASSERT_FALSE(reply.has_id);
    TEST_ASSERT_EQUAL_STRING("plain answer", reply.text);

    char path[80];
    TEST_ASSERT_TRUE(ntfy_poll_path(path, sizeof path, "cardputer", "msg1"));
    TEST_ASSERT_EQUAL_STRING("/cardputer/json?poll=1&since=msg1", path);
    TEST_ASSERT_FALSE(ntfy_poll_path(path, sizeof path, "cardputer", "bad since"));
}

static std::string ntfy_line(const std::string& id, const std::string& message) {
    // Built with ArduinoJson so the inner JSON is escaped the way ntfy does it.
    JsonDocument doc;
    doc["id"] = id;
    doc["time"] = 1766620800;
    doc["expires"] = 1766664000;
    doc["event"] = "message";
    doc["topic"] = "cg-0123456789abcdef0123456789abcdef";
    doc["message"] = message;
    std::string line;
    serializeJson(doc, line);
    return line;
}

static std::string reply_json(const std::string& id, const std::string& text) {
    JsonDocument doc;
    doc["id"] = id;
    doc["text"] = text;
    std::string body;
    serializeJson(doc, body);
    return body;
}

static std::vector<ReplyBody> g_replies;

// Same path as the firmware: body bytes in small reads, lines, notes, inbox.
static void feed_poll(NtfyInbox* in, const std::string& body) {
    static NtfyLines lines;
    ntfy_lines_init(&lines);
    g_replies.clear();
    for (size_t i = 0; i < body.size(); i += 128) {
        size_t n = body.size() - i < 128 ? body.size() - i : 128;
        ntfy_lines_write(&lines, (const uint8_t*)body.data() + i, n,
                         [](const char* line, void* ctx) {
                             NtfyNote note;
                             ReplyBody reply;
                             if (ntfy_parse_line(line, &note) == NtfyKind::Message &&
                                 ntfy_inbox_accept((NtfyInbox*)ctx, note, &reply)) {
                                 g_replies.push_back(reply);
                             }
                         },
                         in);
    }
}

static void test_long_replies(void) {
    NtfyInbox in;
    ntfy_inbox_init(&in);
    ntfy_inbox_polled(&in);

    // The README's documented size, with quotes and newlines in it.
    std::string text;
    while (text.size() < 299) text += text.size() % 20 == 19 ? '"' : text.size() % 31 == 30 ? '\n' : 'a';
    feed_poll(&in, ntfy_line("m1", reply_json("ab12", text)) + "\n");
    TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("ab12", g_replies[0].id);
    TEST_ASSERT_EQUAL_STRING(text.c_str(), g_replies[0].text);

    // From just over the screen size to past ntfy's 4096-byte limit: always
    // delivered, matched, and marked as cut. The next line still arrives.
    for (size_t size : {320, 400, 990, 1000, 1024, 1500, 2300, 2400, 2560, 4096, 9000}) {
        std::string long_text(size, 'b');
        std::string next = "n" + std::to_string(size);
        feed_poll(&in, ntfy_line("m" + std::to_string(size), reply_json("ab12", long_text)) + "\n" +
                           ntfy_line(next, reply_json("cd34", "after")) + "\n");
        TEST_ASSERT_EQUAL_INT(2, (int)g_replies.size());
        TEST_ASSERT_TRUE(g_replies[0].has_id);
        TEST_ASSERT_EQUAL_STRING("ab12", g_replies[0].id);
        TEST_ASSERT_EQUAL_STRING((std::string(kReplyChars - 4, 'b') + "...").c_str(), g_replies[0].text);
        TEST_ASSERT_EQUAL_STRING("cd34", g_replies[1].id);
        TEST_ASSERT_EQUAL_STRING(next.c_str(), in.cursor);
    }

    // Escapes take the most room: every character here costs four in the line.
    feed_poll(&in, ntfy_line("q1", reply_json("ab12", std::string(3000, '"'))) + "\n");
    TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING((std::string(kReplyChars - 4, '"') + "...").c_str(), g_replies[0].text);

    // A cut never leaves half a character, at any offset.
    for (int pad = 0; pad < 4; ++pad) {
        std::string emoji(pad, 'x');
        for (int i = 0; i < 700; ++i) emoji += "\xF0\x9F\x98\x80";
        feed_poll(&in, ntfy_line("e" + std::to_string(pad), reply_json("ab12", emoji)) + "\n");
        TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
        std::string got = g_replies[0].text;
        TEST_ASSERT_EQUAL_INT(0, (int)((got.size() - 3 - pad) % 4));
        TEST_ASSERT_EQUAL_STRING("...", got.substr(got.size() - 3).c_str());
    }

    // \\u escapes, in a body long enough to be cut.
    std::string escaped = "{\"id\":\"ab12\",\"text\":\"";
    for (int i = 0; i < 400; ++i) escaped += "\\u00e9";
    feed_poll(&in, ntfy_line("u1", escaped + "\"}") + "\n");
    TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("ab12", g_replies[0].id);
    TEST_ASSERT_EQUAL_MEMORY("\xC3\xA9\xC3\xA9", g_replies[0].text, 4);
    TEST_ASSERT_EQUAL_STRING("...", g_replies[0].text + strlen(g_replies[0].text) - 3);

    NtfyNote note;
    TEST_ASSERT_EQUAL(NtfyKind::Malformed, ntfy_parse_line("{\"id\":\"x\",\"event\":\"mess", &note));
    ReplyBody reply;
    TEST_ASSERT_EQUAL(ReplyKind::Plain, reply_parse("{not json", &reply));
    TEST_ASSERT_EQUAL(ReplyKind::Plain, reply_parse("{", &reply));
}

static void test_inbox(void) {
    std::string stale = ntfy_line("old1", reply_json("9999", "yesterday")) + "\n";
    std::string mine = ntfy_line("new1", reply_json("ab12", "it is up")) + "\n";
    std::string plain = ntfy_line("new2", "plain answer") + "\n";

    // Normal boot: the note already on the topic is skipped, the reply shown.
    NtfyInbox in;
    ntfy_inbox_init(&in);
    TEST_ASSERT_EQUAL_STRING("latest", ntfy_inbox_since(&in));
    feed_poll(&in, stale);
    ntfy_inbox_polled(&in);
    TEST_ASSERT_EQUAL_INT(0, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("old1", ntfy_inbox_since(&in));
    ntfy_inbox_sent(&in, "ab12");
    feed_poll(&in, stale + mine + plain);
    TEST_ASSERT_EQUAL_INT(2, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("it is up", g_replies[0].text);
    TEST_ASSERT_EQUAL_STRING("plain answer", g_replies[1].text);

    // The boot poll failed, so ntfy_inbox_polled was never called. The reply
    // still arrives, and the stale note still does not.
    ntfy_inbox_init(&in);
    ntfy_inbox_sent(&in, "ab12");
    TEST_ASSERT_EQUAL_STRING("all", ntfy_inbox_since(&in));
    feed_poll(&in, stale + mine);
    TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("ab12", g_replies[0].id);
    ntfy_inbox_polled(&in);
    feed_poll(&in, mine + plain);
    TEST_ASSERT_EQUAL_INT(1, (int)g_replies.size());
    TEST_ASSERT_EQUAL_STRING("plain answer", g_replies[0].text);

    // An empty topic at boot leaves no cursor. Everything after it is new.
    ntfy_inbox_init(&in);
    feed_poll(&in, "");
    ntfy_inbox_polled(&in);
    TEST_ASSERT_EQUAL_STRING("all", ntfy_inbox_since(&in));
}

static void test_match(void) {
    Task tasks[kMaxPending];
    memset(tasks, 0, sizeof tasks);
    char id[8];
    format_request_id(0xAB12, id);
    TEST_ASSERT_EQUAL_STRING("ab12", id);
    TEST_ASSERT_EQUAL_INT(0, tasks_add(tasks, kMaxPending, id, "check deploy"));
    TEST_ASSERT_EQUAL_INT(1, tasks_pending(tasks, kMaxPending));
    TaskReply one{true, "ab12", "it is up"};
    int index = -1;
    TEST_ASSERT_EQUAL(TaskMatch::Matched, tasks_match(tasks, kMaxPending, one, &index));
    TEST_ASSERT_EQUAL_INT(0, index);
    tasks_clear(tasks, index);

    tasks_add(tasks, kMaxPending, "aa01", "one");
    tasks_add(tasks, kMaxPending, "bb02", "two");
    TaskReply plain{false, "", "which one"};
    TEST_ASSERT_EQUAL(TaskMatch::Unmatched, tasks_match(tasks, kMaxPending, plain, &index));
    tasks_clear(tasks, tasks_find(tasks, kMaxPending, "bb02"));
    TEST_ASSERT_EQUAL(TaskMatch::Matched, tasks_match(tasks, kMaxPending, plain, &index));
    TEST_ASSERT_EQUAL_STRING("aa01", tasks[index].id);

    SeenIds seen;
    seen_ids_init(&seen);
    TEST_ASSERT_FALSE(seen_ids_check(&seen, "msg1"));
    TEST_ASSERT_TRUE(seen_ids_check(&seen, "msg1"));
    TEST_ASSERT_FALSE(seen_ids_check(&seen, "msg2"));
}

static void test_screen(void) {
    StatusView view{};
    view.battery_percent = 100;
    view.wifi_up = true;
    view.volume = 6;
    view.note = "REC";
    char line[41];
    format_status(line, view);
    TEST_ASSERT_EQUAL_INT(40, (int)strlen(line));
    TEST_ASSERT_EQUAL_MEMORY("BOT wifi 100% p0 v6 ", line, 20);
    TEST_ASSERT_EQUAL_MEMORY("REC", line + 21, 3);

    view.grok = true;
    view.wifi_up = false;
    view.wifi_busy = true;
    view.battery_percent = -1;
    view.pending = 12;
    view.volume = 10;
    view.note = "";
    format_status(line, view);
    TEST_ASSERT_EQUAL_MEMORY("GRK ....  --% p* v10", line, 20);

    char row1[41];
    char row2[41];
    render_input(row1, row2, "> ", "hi", true);
    TEST_ASSERT_EQUAL_MEMORY("> hi_", row1, 5);

    char wrapped[4][41];
    bool truncated = false;
    int n = wrap_lines("hello world", 8, wrapped, 4, &truncated);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING("hello", wrapped[0]);
    TEST_ASSERT_EQUAL_STRING("world", wrapped[1]);
    TEST_ASSERT_FALSE(truncated);

    char spoken[64];
    prepare_tts_text(spoken, sizeof spoken, "  Hello\n*world*  ");
    TEST_ASSERT_EQUAL_STRING("Hello world", spoken);
}

static void test_redact(void) {
    char text[128];
    snprintf(text, sizeof text, "denied Bearer super-secret-key for xai-real-key");
    const char* secrets[] = {"xai-real-key"};
    redact_text(text, secrets, 1);
    TEST_ASSERT_NULL(strstr(text, "super-secret-key"));
    TEST_ASSERT_NULL(strstr(text, "xai-real-key"));
    TEST_ASSERT_NOT_NULL(strstr(text, "Bearer ***"));
}

static void test_ws_roundtrip(void) {
    const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
    const char* msg = "{\"type\":\"audio.done\"}";
    uint8_t frame[64];
    size_t n = ws_client_frame(0x1, (const uint8_t*)msg, strlen(msg), mask, frame, sizeof frame);
    TEST_ASSERT_TRUE(n > strlen(msg));
    TEST_ASSERT_EQUAL_UINT8(0x81, frame[0]);
    TEST_ASSERT_TRUE(frame[1] & 0x80);

    uint8_t server[64];
    server[0] = 0x81;
    server[1] = (uint8_t)strlen(msg);
    memcpy(server + 2, msg, strlen(msg));
    WsRx rx;
    ws_rx_init(&rx);
    size_t consumed = 0;
    WsFeed feed = ws_rx_feed(&rx, server, 2 + strlen(msg), &consumed);
    TEST_ASSERT_EQUAL(WsFeed::Frame, feed);
    TEST_ASSERT_EQUAL_UINT8(0x1, rx.opcode);
    TEST_ASSERT_EQUAL_STRING(msg, (char*)rx.payload);

    uint8_t binary[8] = {0x82, 4, 1, 2, 3, 4};
    ws_rx_init(&rx);
    feed = ws_rx_feed(&rx, binary, sizeof binary, &consumed);
    TEST_ASSERT_EQUAL(WsFeed::Frame, feed);
    TEST_ASSERT_EQUAL_UINT8(0x2, rx.opcode);
    TEST_ASSERT_EQUAL_UINT(4, rx.have);
    TEST_ASSERT_EQUAL_UINT8(1, rx.payload[0]);
    TEST_ASSERT_EQUAL_UINT8(4, rx.payload[3]);
}

static void test_wav(void) {
    uint8_t raw[4] = {0, 1, 2, 3};
    WavInfo info = wav_peek(raw, sizeof raw);
    TEST_ASSERT_EQUAL(WavPeek::Raw, info.kind);
    uint8_t hdr[44];
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "RIFF", 4);
    memcpy(hdr + 8, "WAVE", 4);
    memcpy(hdr + 12, "fmt ", 4);
    memcpy(hdr + 36, "data", 4);
    info = wav_peek(hdr, sizeof hdr);
    TEST_ASSERT_EQUAL(WavPeek::Pcm, info.kind);
    TEST_ASSERT_EQUAL_UINT(44, info.offset);
    info = wav_peek(hdr, 8);
    TEST_ASSERT_EQUAL(WavPeek::NeedMore, info.kind);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_budget);
    RUN_TEST(test_json_escape);
    RUN_TEST(test_chat_body);
    RUN_TEST(test_url);
    RUN_TEST(test_headers_and_chunked);
    RUN_TEST(test_lines);
    RUN_TEST(test_config_example);
    RUN_TEST(test_commands);
    RUN_TEST(test_sse);
    RUN_TEST(test_stt);
    RUN_TEST(test_ntfy_and_reply);
    RUN_TEST(test_long_replies);
    RUN_TEST(test_inbox);
    RUN_TEST(test_match);
    RUN_TEST(test_screen);
    RUN_TEST(test_redact);
    RUN_TEST(test_ws_roundtrip);
    RUN_TEST(test_wav);
    return UNITY_END();
}
