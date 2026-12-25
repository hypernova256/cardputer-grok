// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256

#include "audio.h"

#include "budget.h"
#include "net.h"

#include <M5Cardputer.h>

static int s_level = 6;
static bool s_speaker = false;
static Chime s_chime = Chime::Click;
static bool s_chime_ready = false;
static int16_t s_chime_pcm[2048];
static size_t s_chime_len = 0;
static int16_t s_play[3][512];
static int s_play_i = 0;

// Mic.record() only queues a pointer; the driver's task fills the block later.
// The blocks therefore have to be static, and one is read only after the
// driver has let go of it. Two are enough: the driver queues at most two.
static constexpr size_t kMicBlockSamples = 800;  // 50 ms
static int16_t s_mic_block[2][kMicBlockSamples];
static size_t s_mic_oldest = 0;
static size_t s_mic_queued = 0;

// Headphone jack: the ES8311 OUTP net (DAC_P on the ADV schematic) feeds the
// NS4150B amp and the PJ-342 jack. HP_DET turns the amp off through a 2N7002
// when a plug is inserted. M5Unified's ADV speaker callback also sets ES8311
// register 0x13 to enable the codec headphone driver. One playRaw call is
// therefore the speaker path and the jack path. There is no software switch.

static void write_square(int16_t* dst, size_t n, int freq, int16_t amp) {
    if (freq < 50) {
        freq = 50;
    }
    int period = kMicRateHz / freq;
    if (period < 2) {
        period = 2;
    }
    for (size_t i = 0; i < n; ++i) {
        dst[i] = ((i % (size_t)period) < (size_t)period / 2) ? amp : (int16_t)-amp;
    }
}

static void queue_notes(const int* freq, const int* ms, int count) {
    size_t at = 0;
    for (int i = 0; i < count; ++i) {
        size_t n = (size_t)kMicRateHz * (size_t)ms[i] / 1000;
        if (at + n > sizeof s_chime_pcm / sizeof s_chime_pcm[0]) {
            break;
        }
        write_square(s_chime_pcm + at, n, freq[i], 7000);
        at += n;
    }
    s_chime_len = at;
    s_chime_ready = at > 0;
}

void audio_begin() {
    audio_use_speaker();
    audio_set_level(s_level);
}

void audio_set_level(int level) {
    if (level < 0) {
        level = 0;
    }
    if (level > 10) {
        level = 10;
    }
    s_level = level;
    uint8_t raw = level == 0 ? 0 : (uint8_t)(level * 24);
    if (level == 10) {
        raw = 255;
    }
    M5Cardputer.Speaker.setVolume(raw);
    M5Cardputer.Speaker.setAllChannelVolume(raw);
}

int audio_level() {
    return s_level;
}

void audio_use_speaker() {
    if (M5Cardputer.Mic.isRunning()) {
        M5Cardputer.Mic.end();
    }
    if (!M5Cardputer.Speaker.isRunning()) {
        M5Cardputer.Speaker.begin();
    }
    s_speaker = true;
    audio_set_level(s_level);
}

void audio_use_mic() {
    s_chime_ready = false;
    if (M5Cardputer.Speaker.isRunning()) {
        M5Cardputer.Speaker.end();
    }
    if (!M5Cardputer.Mic.isRunning()) {
        s_mic_oldest = s_mic_queued = 0;
        M5Cardputer.Mic.begin();
    }
    s_speaker = false;
}

void audio_pump_mic() {
    if (s_speaker) {
        return;
    }
    // The driver fills blocks in the order they were queued.
    while (s_mic_queued > M5Cardputer.Mic.isRecording()) {
        net_push_mic(s_mic_block[s_mic_oldest], kMicBlockSamples);
        s_mic_oldest ^= 1;
        --s_mic_queued;
    }
    while (s_mic_queued < 2) {
        int16_t* block = s_mic_block[(s_mic_oldest + s_mic_queued) & 1];
        if (!M5Cardputer.Mic.record(block, kMicBlockSamples, (uint32_t)kMicRateHz)) {
            return;
        }
        ++s_mic_queued;
    }
}

void audio_request_chime(Chime chime, bool enabled) {
    if (!enabled || !s_speaker || s_level == 0) {
        return;
    }
    if (chime == Chime::Click) {
        const int f[] = {2000};
        const int m[] = {10};
        queue_notes(f, m, 1);
    } else if (chime == Chime::Sent) {
        const int f[] = {880, 1320};
        const int m[] = {40, 50};
        queue_notes(f, m, 2);
    } else if (chime == Chime::Reply) {
        const int f[] = {523, 659, 784};
        const int m[] = {45, 45, 70};
        queue_notes(f, m, 3);
    } else if (chime == Chime::Boot) {
        const int f[] = {660, 880};
        const int m[] = {40, 60};
        queue_notes(f, m, 2);
    }
}

bool audio_busy() {
    if (!s_speaker) {
        return false;
    }
    return s_chime_ready || M5Cardputer.Speaker.isPlaying() || net_pcm_waiting();
}

void audio_note_pcm_ready() {}

void audio_pump() {
    if (!s_speaker) {
        return;
    }
    if (s_chime_ready) {
        if (!M5Cardputer.Speaker.isPlaying()) {
            // The chime buffer stays valid until the next chime replaces it.
            // playRaw does not copy, so this buffer is not reused until idle.
            M5Cardputer.Speaker.playRaw(s_chime_pcm, s_chime_len, (uint32_t)kMicRateHz, false, 1,
                                        0, true);
            s_chime_ready = false;
        }
        return;
    }
    // Two queued blocks max, three buffers, so the one we fill is not in flight.
    if (M5Cardputer.Speaker.isPlaying(0) >= 2) {
        return;
    }
    size_t n = net_take_pcm(s_play[s_play_i], 512);
    if (n == 0) {
        return;
    }
    M5Cardputer.Speaker.playRaw(s_play[s_play_i], n, (uint32_t)kMicRateHz, false, 1, 0, false);
    s_play_i = (s_play_i + 1) % 3;
}
