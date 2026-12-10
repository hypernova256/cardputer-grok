// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "config_parse.h"

#include "buf.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

static bool https_or_empty(const char* value, const char* field, char* err, size_t err_cap) {
    if (!value || !value[0]) {
        return true;
    }
    if (strncmp(value, "https://", 8) != 0) {
        snprintf(err, err_cap, "%s must start with https://", field);
        return false;
    }
    if (strchr(value, '@')) {
        snprintf(err, err_cap, "%s must not contain userinfo", field);
        return false;
    }
    return true;
}

static bool topic_ok(const char* topic) {
    if (!topic || !topic[0]) {
        return true;
    }
    for (const char* p = topic; *p; ++p) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static void apply_audio_defaults(AppConfig* out) {
    out->volume = 6;
    out->key_click = false;
    out->sent_chime = true;
    out->reply_chime = true;
    out->speak_replies = false;
    out->has_audio_defaults = false;
}

bool config_parse(const char* json, AppConfig* out, char* err, size_t err_cap) {
    if (err && err_cap) {
        err[0] = 0;
    }
    if (!json || !out) {
        copy_str(err, err_cap, "empty config");
        return false;
    }
    memset(out, 0, sizeof *out);
    apply_audio_defaults(out);
    JsonDocument doc;
    DeserializationError derr = deserializeJson(doc, json);
    if (derr) {
        snprintf(err, err_cap, "config json: %s", derr.c_str());
        return false;
    }
    JsonArray wifi = doc["wifi"].as<JsonArray>();
    int count = 0;
    if (!wifi.isNull()) {
        for (JsonVariant net : wifi) {
            if (count >= kMaxWifi) {
                break;
            }
            const char* ssid = net["ssid"] | "";
            const char* password = net["password"] | "";
            if (!ssid[0]) {
                continue;
            }
            copy_str(out->wifi[count].ssid, sizeof out->wifi[count].ssid, ssid);
            copy_str(out->wifi[count].password, sizeof out->wifi[count].password, password);
            ++count;
        }
    }
    out->wifi_count = count;
    out->link_mode = LinkMode::Account;
    char mode_raw[16];
    copy_str(mode_raw, sizeof mode_raw, doc["mode"] | "account");
    for (char* p = mode_raw; *p; ++p) {
        if (*p >= 'A' && *p <= 'Z') {
            *p = (char)(*p - 'A' + 'a');
        }
    }
    if (strcmp(mode_raw, "account") == 0 || mode_raw[0] == 0) {
        out->link_mode = LinkMode::Account;
    } else if (strcmp(mode_raw, "api") == 0) {
        out->link_mode = LinkMode::Api;
    } else {
        copy_str(err, err_cap, "mode must be account or api");
        return false;
    }
    copy_str(out->xai_api_key, sizeof out->xai_api_key, doc["xai_api_key"] | "");
    copy_str(out->model, sizeof out->model, doc["model"] | "grok-4.7");
    if (!out->model[0]) {
        copy_str(out->model, sizeof out->model, "grok-4.7");
    }
    copy_str(out->stt_language, sizeof out->stt_language, doc["stt_language"] | "en");
    copy_str(out->tts_voice, sizeof out->tts_voice, doc["tts_voice"] | "eve");
    copy_str(out->tts_language, sizeof out->tts_language, doc["tts_language"] | "en");
    copy_str(out->webhook_url, sizeof out->webhook_url, doc["webhook_url"] | "");
    copy_str(out->webhook_header_name, sizeof out->webhook_header_name,
             doc["webhook_header_name"] | "Authorization");
    if (!out->webhook_header_name[0]) {
        copy_str(out->webhook_header_name, sizeof out->webhook_header_name, "Authorization");
    }
    copy_str(out->webhook_header_value, sizeof out->webhook_header_value,
             doc["webhook_header_value"] | "");
    copy_str(out->ntfy_base_url, sizeof out->ntfy_base_url, doc["ntfy_base_url"] | "https://ntfy.sh");
    if (!out->ntfy_base_url[0]) {
        copy_str(out->ntfy_base_url, sizeof out->ntfy_base_url, "https://ntfy.sh");
    }
    copy_str(out->ntfy_topic, sizeof out->ntfy_topic, doc["ntfy_topic"] | "");
    copy_str(out->ntfy_token, sizeof out->ntfy_token, doc["ntfy_token"] | "");

    if (!https_or_empty(out->webhook_url, "webhook_url", err, err_cap) ||
        !https_or_empty(out->ntfy_base_url, "ntfy_base_url", err, err_cap)) {
        return false;
    }
    // Trim one trailing slash so path joins stay single-slash.
    size_t nlen = strlen(out->ntfy_base_url);
    if (nlen > 0 && out->ntfy_base_url[nlen - 1] == '/') {
        out->ntfy_base_url[nlen - 1] = 0;
    }
    if (!topic_ok(out->ntfy_topic)) {
        copy_str(err, err_cap, "ntfy_topic must be letters, digits, _ or -");
        return false;
    }
    if (doc["volume"].is<int>() || doc["key_click"].is<bool>() ||
        doc["speak_replies"].is<bool>()) {
        out->has_audio_defaults = true;
        out->volume = doc["volume"] | out->volume;
        out->key_click = doc["key_click"] | out->key_click;
        out->sent_chime = doc["sent_chime"] | out->sent_chime;
        out->reply_chime = doc["reply_chime"] | out->reply_chime;
        out->speak_replies = doc["speak_replies"] | out->speak_replies;
    }
    if (out->volume < 0) {
        out->volume = 0;
    }
    if (out->volume > 10) {
        out->volume = 10;
    }
    return true;
}

bool prefs_parse(const char* json, AudioPrefs* out) {
    if (!json || !out) {
        return false;
    }
    JsonDocument doc;
    if (deserializeJson(doc, json)) {
        return false;
    }
    out->volume = doc["volume"] | 6;
    out->key_click = doc["key_click"] | false;
    out->sent_chime = doc["sent_chime"] | true;
    out->reply_chime = doc["reply_chime"] | true;
    out->speak_replies = doc["speak_replies"] | false;
    if (out->volume < 0) {
        out->volume = 0;
    }
    if (out->volume > 10) {
        out->volume = 10;
    }
    return true;
}

bool prefs_format(const AudioPrefs* prefs, char* dst, size_t cap) {
    if (!prefs || !dst || cap < 8) {
        return false;
    }
    int n = snprintf(dst, cap,
                     "{\"volume\":%d,\"key_click\":%s,\"sent_chime\":%s,"
                     "\"reply_chime\":%s,\"speak_replies\":%s}\n",
                     prefs->volume, prefs->key_click ? "true" : "false",
                     prefs->sent_chime ? "true" : "false",
                     prefs->reply_chime ? "true" : "false",
                     prefs->speak_replies ? "true" : "false");
    return n > 0 && (size_t)n < cap;
}

void audio_prefs_from_config(const AppConfig* cfg, AudioPrefs* prefs) {
    prefs->volume = cfg->volume;
    prefs->key_click = cfg->key_click;
    prefs->sent_chime = cfg->sent_chime;
    prefs->reply_chime = cfg->reply_chime;
    prefs->speak_replies = cfg->speak_replies;
}
