// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256
//
// Bot mode is the home screen. A typed line is sent with Enter. Hold Opt to
// talk; release, then Enter sends the transcript and Esc drops it. Grok chat
// is the /grok screen. The network task owns TLS, so this loop stays on the
// keyboard and the display while a reply is in flight.

#include "app.h"

#include "audio.h"
#include "budget.h"
#include "command.h"
#include "keys.h"
#include "net.h"
#include "screen_text.h"
#include "storage.h"
#include "tasks.h"
#include "ui.h"

#include <M5Cardputer.h>
#include <esp_system.h>
#include <mbedtls/platform_util.h>
#include <stdio.h>
#include <string.h>

enum class Phase { Ready, Record, WaitStt, Confirm };
enum class RunMode { Bot, Grok };

static bool s_cfg_ok = false;
static AudioPrefs s_prefs;
static Task s_tasks[kMaxPending];
static Phase s_phase = Phase::Ready;
static RunMode s_mode = RunMode::Bot;
static char s_input[kMaxTaskText + 1];
static char s_stash[kMaxTaskText + 1];
static bool s_stashed = false;
static char s_stream[kHistoryChars + 1];
static bool s_streaming = false;
static char s_tts[kTtsMaxChars + 1];
static bool s_tts_wait = false;
static bool s_voice_hinted = false;
static int s_spin = 0;
static uint32_t s_spin_ms = 0;

static const char* kVoiceHint = "voice needs an xAI API key";

static void say(const char* text);

static void voice_hint() {
    say(kVoiceHint);
    s_voice_hinted = true;
}

static bool chat_waiting() {
    for (int i = 0; i < kMaxPending; ++i) {
        if (s_tasks[i].state == TaskState::Pending && s_tasks[i].chat) {
            return true;
        }
    }
    return false;
}

static void make_id(char id[8]) {
    for (int attempt = 0; attempt < 5; ++attempt) {
        format_request_id(esp_random() + (uint32_t)attempt, id);
        if (tasks_find(s_tasks, kMaxPending, id) < 0) {
            return;
        }
    }
}
static bool s_cursor = true;
static uint32_t s_cursor_ms = 0;
static int s_battery = -1;
static int s_battery_mv = 0;
static uint32_t s_battery_ms = 0;

static void pending_count_changed() {
    if (s_cfg_ok) {
        net_set_pending(tasks_pending(s_tasks, kMaxPending));
    }
}

static void say(const char* text) {
    char line[96];
    snprintf(line, sizeof line, "%s", text ? text : "");
    ui_log(line);
}

static void say_warn(const char* text) {
    char line[96];
    snprintf(line, sizeof line, "! %s", text ? text : "");
    ui_log(line);
}

static void maybe_speak(const char* text) {
#if CARDPUTER_GROK_ENABLE_TTS
    if (!s_prefs.speak_replies || !text || !text[0]) {
        return;
    }
    if (!s_cfg_ok || !net_has_api_key()) {
        if (!s_voice_hinted) {
            voice_hint();
        }
        return;
    }
    prepare_tts_text(s_tts, sizeof s_tts, text);
    s_tts_wait = s_tts[0] != 0;
#else
    (void)text;
#endif
}

static void show_help() {
    ui_log("hold opt, speak, release");
    ui_log("enter sends. esc drops it");
    ui_log("fn up/down volume");
    ui_log("fn left/right scrolls");
    ui_log("/bot /grok /voice on|off");
    ui_log("/click /sent /reply on|off");
    ui_log("/vol 0-10 /clear /status");
    ui_log("/cancel drops oldest wait");
}

static void show_status() {
    char line[80];
    snprintf(line, sizeof line, "v%s %s", kFirmwareVersion, s_mode == RunMode::Grok ? "grok" : "bot");
    ui_log(line);
    snprintf(line, sizeof line, "heap %u min %u", (unsigned)net_heap_free(), (unsigned)net_heap_min());
    ui_log(line);
    snprintf(line, sizeof line, "rssi %d bat %d mV", net_rssi(), s_battery_mv);
    ui_log(line);
    snprintf(line, sizeof line, "pending %d vol %d voice %s", tasks_pending(s_tasks, kMaxPending),
             s_prefs.volume, s_prefs.speak_replies ? "on" : "off");
    ui_log(line);
#if CARDPUTER_GROK_ENABLE_TTS
    ui_log("tts built in, pcm 16k");
#else
    ui_log("tts not in this build");
#endif
    int idx = tasks_oldest_pending(s_tasks, kMaxPending);
    if (idx >= 0) {
        snprintf(line, sizeof line, "wait %s %s", s_tasks[idx].id, s_tasks[idx].preview);
        ui_log(line);
    }
}

static bool apply_toggle(CommandKind kind, const Command& cmd) {
    bool* flag = 0;
    const char* name = "";
    if (kind == CommandKind::Voice) {
        flag = &s_prefs.speak_replies;
        name = "voice";
    } else if (kind == CommandKind::Click) {
        flag = &s_prefs.key_click;
        name = "click";
    } else if (kind == CommandKind::Sent) {
        flag = &s_prefs.sent_chime;
        name = "sent";
    } else if (kind == CommandKind::Reply) {
        flag = &s_prefs.reply_chime;
        name = "reply";
    } else {
        return false;
    }
    if (cmd.volume == 0) {
        *flag = !*flag;
    } else {
        *flag = cmd.on;
    }
    if (kind == CommandKind::Voice && *flag && s_cfg_ok && !net_has_api_key()) {
        *flag = false;
        voice_hint();
        return true;
    }
#if !CARDPUTER_GROK_ENABLE_TTS
    if (kind == CommandKind::Voice && *flag) {
        *flag = false;
        say_warn("tts not in this build");
        return true;
    }
#endif
    char line[40];
    snprintf(line, sizeof line, "%s %s", name, *flag ? "on" : "off");
    say(line);
    if (s_cfg_ok) {
        storage_save_prefs(&s_prefs);
    }
    return true;
}

static void run_command(const Command& cmd) {
    if (cmd.kind == CommandKind::Unknown) {
        say_warn(cmd.error[0] ? cmd.error : "unknown command");
        return;
    }
    if (cmd.kind == CommandKind::Grok) {
        s_mode = RunMode::Grok;
        say("grok chat");
        return;
    }
    if (cmd.kind == CommandKind::Bot) {
        s_mode = RunMode::Bot;
        say("bot mode");
        return;
    }
    if (cmd.kind == CommandKind::Clear) {
        ui_clear_log();
        return;
    }
    if (cmd.kind == CommandKind::Help) {
        show_help();
        return;
    }
    if (cmd.kind == CommandKind::Status) {
        show_status();
        return;
    }
    if (cmd.kind == CommandKind::Cancel) {
        int idx = tasks_oldest_pending(s_tasks, kMaxPending);
        if (idx < 0) {
            say("nothing waiting");
        } else {
            char line[40];
            snprintf(line, sizeof line, "dropped %s", s_tasks[idx].id);
            tasks_clear(s_tasks, idx);
            pending_count_changed();
            say(line);
        }
        return;
    }
    if (cmd.kind == CommandKind::VolQuery) {
        char line[24];
        snprintf(line, sizeof line, "vol %d", s_prefs.volume);
        say(line);
        return;
    }
    if (cmd.kind == CommandKind::VolSet || cmd.kind == CommandKind::VolUp ||
        cmd.kind == CommandKind::VolDown) {
        int level = s_prefs.volume;
        if (cmd.kind == CommandKind::VolSet) level = cmd.volume;
        if (cmd.kind == CommandKind::VolUp) ++level;
        if (cmd.kind == CommandKind::VolDown) --level;
        if (level < 0) level = 0;
        if (level > 10) level = 10;
        s_prefs.volume = level;
        audio_set_level(level);
        if (s_cfg_ok) storage_save_prefs(&s_prefs);
        char line[24];
        snprintf(line, sizeof line, "vol %d", level);
        say(line);
        return;
    }
    apply_toggle(cmd.kind, cmd);
}

static void send_current_line() {
    while (s_input[0] == ' ') {
        memmove(s_input, s_input + 1, strlen(s_input));
    }
    size_t n = strlen(s_input);
    while (n && s_input[n - 1] == ' ') {
        s_input[--n] = 0;
    }
    if (!s_input[0]) {
        return;
    }
    Command cmd = command_parse(s_input);
    if (cmd.kind != CommandKind::NotCommand) {
        run_command(cmd);
        s_input[0] = 0;
        s_phase = Phase::Ready;
        return;
    }
    if (!s_cfg_ok) {
        say_warn("no config on sd");
        return;
    }
    if (!net_wifi_up()) {
        say_warn(net_wifi_busy() ? "wifi..." : "no wifi");
        return;
    }
    if (s_mode == RunMode::Grok && !net_account_mode()) {
        if (!net_has_api_key()) {
            say_warn("api mode needs an xAI API key");
            return;
        }
        if (net_busy()) {
            say_warn("busy");
            return;
        }
        char line[kMaxTaskText + 8];
        snprintf(line, sizeof line, "you %s", s_input);
        ui_log(line);
        if (!net_submit_chat(0, s_input)) {
            say_warn("busy");
            return;
        }
        s_stream[0] = 0;
        s_streaming = true;
        s_input[0] = 0;
        s_phase = Phase::Ready;
        return;
    }
    if (s_mode == RunMode::Grok) {
        char id[8];
        make_id(id);
        int slot = tasks_add(s_tasks, kMaxPending, id, s_input, true);
        if (slot < 0) {
            say_warn("too many waiting");
            return;
        }
        if (!net_submit_chat(id, s_input)) {
            tasks_clear(s_tasks, slot);
            say_warn("busy");
            return;
        }
        char line[kMaxTaskText + 12];
        snprintf(line, sizeof line, "you %s", s_input);
        ui_log(line);
        audio_request_chime(Chime::Sent, s_prefs.sent_chime);
        pending_count_changed();
        s_input[0] = 0;
        s_phase = Phase::Ready;
        return;
    }
    char id[8];
    make_id(id);
    int slot = tasks_add(s_tasks, kMaxPending, id, s_input);
    if (slot < 0) {
        say_warn("too many waiting");
        return;
    }
    if (!net_submit_task(id, s_input)) {
        tasks_clear(s_tasks, slot);
        say_warn("busy");
        return;
    }
    char line[kMaxTaskText + 12];
    snprintf(line, sizeof line, "> %s %s", id, s_input);
    ui_log(line);
    audio_request_chime(Chime::Sent, s_prefs.sent_chime);
    pending_count_changed();
    s_input[0] = 0;
    s_stashed = false;
    s_phase = Phase::Ready;
}

void app_on_char(char c) {
    if (s_phase != Phase::Ready && s_phase != Phase::Confirm) {
        return;
    }
    size_t n = strlen(s_input);
    if (n >= kMaxTaskText) {
        return;
    }
    s_input[n] = c;
    s_input[n + 1] = 0;
    audio_request_chime(Chime::Click, s_prefs.key_click);
}

void app_on_backspace() {
    if (s_phase != Phase::Ready && s_phase != Phase::Confirm) {
        return;
    }
    size_t n = strlen(s_input);
    if (n) {
        s_input[n - 1] = 0;
    }
}

void app_on_enter() {
    if (s_phase == Phase::Ready || s_phase == Phase::Confirm) {
        send_current_line();
    }
}

void app_on_esc() {
    if (s_phase == Phase::Record || s_phase == Phase::WaitStt) {
        net_cancel_stt();
        audio_use_speaker();
    }
    if (s_stashed) {
        memcpy(s_input, s_stash, sizeof s_input);
    } else if (s_phase == Phase::Confirm || s_phase == Phase::WaitStt || s_phase == Phase::Record) {
        s_input[0] = 0;
    }
    s_stashed = false;
    s_phase = Phase::Ready;
    net_cancel_tts();
    s_tts_wait = false;
}

void app_on_volume(int delta) {
    int level = s_prefs.volume + delta;
    if (level < 0) level = 0;
    if (level > 10) level = 10;
    s_prefs.volume = level;
    audio_set_level(level);
    if (s_cfg_ok) {
        storage_save_prefs(&s_prefs);
    }
}

void app_on_scroll(int delta) { ui_scroll(delta); }

void app_on_ptt(bool down) {
    if (down) {
        if (s_phase == Phase::Record) {
            return;
        }
        if (!s_cfg_ok) {
            say_warn("no config on sd");
            return;
        }
        if (!net_has_api_key()) {
            voice_hint();
            return;
        }
        if (!net_wifi_up()) {
            say_warn("no wifi");
            return;
        }
        memcpy(s_stash, s_input, sizeof s_stash);
        s_stashed = true;
        s_input[0] = 0;
        audio_use_mic();
        if (!net_begin_stt()) {
            audio_use_speaker();
            memcpy(s_input, s_stash, sizeof s_input);
            s_stashed = false;
            say_warn("busy");
            return;
        }
        s_phase = Phase::Record;
        return;
    }
    if (s_phase != Phase::Record) {
        return;
    }
    audio_pump_mic();  // Blocks finished since the last loop belong to this recording.
    net_finish_stt();
    audio_use_speaker();
    s_phase = Phase::WaitStt;
}

static void restore_stash() {
    if (s_stashed) {
        memcpy(s_input, s_stash, sizeof s_input);
        s_stashed = false;
    }
}

static void drain_net() {
    if (!s_cfg_ok) {
        return;
    }
    char err[96];
    if (net_take_error(err, sizeof err)) {
        say_warn(err);
        if (s_phase == Phase::WaitStt || s_phase == Phase::Record) {
            audio_use_speaker();
            restore_stash();
            s_phase = Phase::Ready;
        }
    }
    char id[8];
    int code = 0;
    if (net_take_webhook(id, sizeof id, &code)) {
        if (code == 200) {
            char line[32];
            snprintf(line, sizeof line, "queued %s", id);
            say(line);
        } else {
            int idx = tasks_find(s_tasks, kMaxPending, id);
            if (idx >= 0) {
                tasks_clear(s_tasks, idx);
                pending_count_changed();
            }
        }
    }
    NetReply reply;
    while (net_take_reply(&reply)) {
        TaskReply view{reply.has_id, reply.id, reply.text};
        int index = -1;
        TaskMatch match = tasks_match(s_tasks, kMaxPending, view, &index);
        if (match == TaskMatch::Matched && index >= 0) {
            char line[kReplyChars + 12];
            snprintf(line, sizeof line, "%s %s", s_tasks[index].id, reply.text);
            tasks_clear(s_tasks, index);
            pending_count_changed();
            ui_log(line);
            audio_request_chime(Chime::Reply, s_prefs.reply_chime);
            maybe_speak(reply.text);
        } else {
            ui_log(reply.text[0] ? reply.text : "(empty reply)");
            say_warn("unmatched reply");
        }
    }
    char delta[48];
    while (net_read_chat(delta, (int)sizeof delta) > 0) {
        size_t have = strlen(s_stream);
        size_t add = strlen(delta);
        if (have + add >= sizeof s_stream) {
            add = sizeof s_stream - 1 - have;
        }
        memcpy(s_stream + have, delta, add);
        s_stream[have + add] = 0;
    }
    if (net_take_chat_done() && s_streaming) {
        if (s_stream[0]) {
            ui_log(s_stream);
            audio_request_chime(Chime::Reply, s_prefs.reply_chime);
            maybe_speak(s_stream);
        } else {
            say_warn("empty reply");
        }
        s_streaming = false;
    }
    char heard[kMaxTaskText + 1];
    if (net_take_stt(heard, sizeof heard)) {
        memcpy(s_input, heard, sizeof s_input);
        s_input[sizeof s_input - 1] = 0;
        s_phase = Phase::Confirm;
        audio_use_speaker();
    }
}

static void draw_frame() {
    uint32_t now = millis();
    if (now - s_cursor_ms > 450) {
        s_cursor = !s_cursor;
        s_cursor_ms = now;
    }
    if (now - s_battery_ms > 5000) {
        s_battery_ms = now;
        s_battery = M5Cardputer.Power.getBatteryLevel();
        s_battery_mv = M5Cardputer.Power.getBatteryVoltage();
    }
    const char* note = "";
    if (s_phase == Phase::Record) {
        note = net_stt_clipped() ? "clip" : (net_stt_ready() ? "REC" : "link");
    } else if (s_phase == Phase::WaitStt) {
        note = "stt";
    } else if (chat_waiting()) {
        if (now - s_spin_ms > 200) {
            s_spin = (s_spin + 1) % 4;
            s_spin_ms = now;
        }
        static char spin[2];
        spin[0] = "|/-\\"[s_spin];
        spin[1] = 0;
        note = spin;
    } else if (net_thinking()) {
        note = "think";
    } else if (s_streaming) {
        note = "grok";
    } else if (s_tts_wait || net_pcm_waiting()) {
        note = "talk";
    } else if (s_cfg_ok && net_busy()) {
        note = "net";
    }
    StatusView view;
    view.grok = s_mode == RunMode::Grok;
    view.wifi_up = s_cfg_ok && net_wifi_up();
    view.wifi_busy = s_cfg_ok && net_wifi_busy();
    view.battery_percent = s_battery;
    view.pending = tasks_pending(s_tasks, kMaxPending);
    view.volume = s_prefs.volume;
    view.note = note;
    char status[41];
    format_status(status, view);
    ui_set_status(status);

    char pending[41];
    pending[0] = 0;
    if (s_streaming && s_stream[0]) {
        size_t n = strlen(s_stream);
        const char* tail = s_stream;
        if (n > 40) {
            tail = s_stream + n - 40;
        }
        snprintf(pending, sizeof pending, "%s", tail);
    } else {
        int idx = tasks_oldest_pending(s_tasks, kMaxPending);
        if (idx >= 0 && s_tasks[idx].chat) {
            snprintf(pending, sizeof pending, "chat %s", s_tasks[idx].id);
        } else if (idx >= 0) {
            snprintf(pending, sizeof pending, "wait %s %s", s_tasks[idx].id, s_tasks[idx].preview);
        } else if (s_phase == Phase::WaitStt) {
            snprintf(pending, sizeof pending, "hearing...");
        }
    }
    ui_set_pending(pending);

    const char* shown = s_input;
    char partial[kMaxTaskText + 1];
    if (s_phase == Phase::Record || s_phase == Phase::WaitStt) {
        net_stt_partial(partial, sizeof partial);
        shown = partial[0] ? partial : s_input;
    }
    bool cursor = (s_phase == Phase::Ready || s_phase == Phase::Confirm) && s_cursor;
    ui_set_input(s_mode == RunMode::Grok ? "g " : "> ", shown, cursor);
    if (s_phase == Phase::Confirm) {
        ui_set_hint("enter send   esc drop");
    } else if (s_phase == Phase::Record || s_phase == Phase::WaitStt) {
        ui_set_hint(s_phase == Phase::Record ? "release opt to stop" : "transcribing");
    } else if (s_mode == RunMode::Grok && net_account_mode()) {
        ui_set_hint(net_has_api_key() ? "enter asks   opt talk" : "enter asks");
    } else if (s_mode == RunMode::Grok) {
        ui_set_hint("opt talk   enter asks");
    } else {
        ui_set_hint(net_has_api_key() ? "opt talk   enter sends" : "enter sends");
    }
    ui_draw();
}

void app_setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("cardputer-grok %s\n", kFirmwareVersion);
    auto m5cfg = M5.config();
    M5Cardputer.begin(m5cfg, true);
    Serial.printf("board %d adv %d\n", (int)M5.getBoard(), (int)m5::board_t::board_M5CardputerADV);
    ui_begin();
    Serial.printf("lcd %dx%d\n", M5Cardputer.Display.width(), M5Cardputer.Display.height());
    ui_log("  .------------------------.");
    ui_log("  |     cardputer-grok     |");
    ui_log("  |      bot terminal      |");
    ui_log("  '------------------------'");
    audio_begin();
    s_prefs.volume = 6;
    s_prefs.key_click = false;
    s_prefs.sent_chime = true;
    s_prefs.reply_chime = true;
    s_prefs.speak_replies = false;
    audio_set_level(s_prefs.volume);
    AppConfig cfg;
    char err[80];
    if (storage_load(&cfg, &s_prefs, err, sizeof err)) {
        s_cfg_ok = true;
        audio_set_level(s_prefs.volume);
        net_start(&cfg);
        say("reading tasks");
    } else {
        say_warn(err[0] ? err : "config failed");
        say("sd:/cardputer-grok/config.json");
    }
    // The pipeline has its own copy. This one would stay on the loop task's
    // stack, and a plain memset before return may be optimised away.
    mbedtls_platform_zeroize(&cfg, sizeof cfg);
    say("type a task, or hold opt");
    if (s_cfg_ok && s_prefs.speak_replies && !net_has_api_key()) {
        voice_hint();
    }
    say("/help");
    if (s_prefs.sent_chime || s_prefs.reply_chime) {
        audio_request_chime(Chime::Boot, true);
    }
    Serial.printf("heap boot free=%u min=%u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMinFreeHeap());
}

void app_loop() {
    keys_poll();
    drain_net();
    if (s_phase == Phase::Record) {
        audio_pump_mic();
    } else {
        if (s_tts_wait && !audio_busy()) {
            if (!net_submit_tts(s_tts)) {
                // Queue is full. Try again next loop.
            } else {
                s_tts_wait = false;
            }
        }
        audio_pump();
    }
    draw_frame();
    delay(8);
}
