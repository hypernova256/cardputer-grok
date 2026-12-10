// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#pragma once

#include <stddef.h>
#include <stdint.h>

static constexpr int kMaxWifi = 4;

// account: Grok chat and bot tasks both go through the routine webhook.
// api: /grok talks to api.x.ai directly. Voice still needs xai_api_key either way.
enum class LinkMode : uint8_t { Account, Api };

struct WifiNet {
    char ssid[33];
    char password[65];
};

// Secrets live here in RAM after boot. Nothing in this struct is printed.
struct AppConfig {
    WifiNet wifi[kMaxWifi];
    int wifi_count;
    LinkMode link_mode;
    char xai_api_key[128];
    char model[48];
    char stt_language[12];
    char tts_voice[24];
    char tts_language[12];
    char webhook_url[192];
    char webhook_header_name[48];
    char webhook_header_value[180];
    char ntfy_base_url[128];
    char ntfy_topic[64];
    char ntfy_token[96];
    int volume;
    bool key_click;
    bool sent_chime;
    bool reply_chime;
    bool speak_replies;
    bool has_audio_defaults;
};

struct AudioPrefs {
    int volume;
    bool key_click;
    bool sent_chime;
    bool reply_chime;
    bool speak_replies;
};

bool config_parse(const char* json, AppConfig* out, char* err, size_t err_cap);
bool prefs_parse(const char* json, AudioPrefs* out);
bool prefs_format(const AudioPrefs* prefs, char* dst, size_t cap);

void audio_prefs_from_config(const AppConfig* cfg, AudioPrefs* prefs);
