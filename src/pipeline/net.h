// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256
//
// Portable bot pipeline: Wi-Fi, one TLS client, the routine webhook, ntfy,
// Grok chat, streaming speech-to-text, and PCM text-to-speech.
// No display, keyboard, or codec types. A later screenless board can keep
// this file and replace src/cardputer.

#pragma once

#include "budget.h"
#include "config_parse.h"

#include <stddef.h>
#include <stdint.h>

void net_start(const AppConfig* cfg);
void net_set_pending(int pending);

bool net_wifi_up();
bool net_wifi_busy();
int net_rssi();
uint32_t net_heap_free();
uint32_t net_heap_min();
bool net_busy();
bool net_has_api_key();
bool net_account_mode();

bool net_submit_task(const char* id, const char* text);
bool net_submit_chat(const char* id, const char* text);
bool net_begin_stt();
void net_push_mic(const int16_t* samples, size_t count);
void net_finish_stt();
void net_cancel_stt();
bool net_stt_ready();
bool net_stt_clipped();
void net_stt_partial(char* dst, size_t cap);

// Copies the final transcript once. Returns false until it is ready.
bool net_take_stt(char* dst, size_t cap);

bool net_submit_tts(const char* text);
void net_cancel_tts();
size_t net_take_pcm(int16_t* dst, size_t max_samples);
bool net_pcm_waiting();

struct NetReply {
    bool has_id;
    char id[8];
    char text[kReplyChars];
};

bool net_take_reply(NetReply* out);
bool net_take_webhook(char* id, size_t id_cap, int* http_status);
bool net_take_error(char* dst, size_t cap);
int net_read_chat(char* dst, int cap);
bool net_take_chat_done();
bool net_thinking();
