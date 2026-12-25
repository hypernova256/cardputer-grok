// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256
//
// Speaker and microphone for the Cardputer-ADV. The pipeline never calls
// these. It hands the app PCM; this file is the only place that touches the
// ES8311 through M5Cardputer.Speaker and M5Cardputer.Mic.

#pragma once

#include <stddef.h>
#include <stdint.h>

enum class Chime { Click, Sent, Reply, Boot };

void audio_begin();
void audio_set_level(int level);
int audio_level();

// The codec is full duplex on the ADV, but M5Unified still runs the mic and
// the speaker as one owner at a time. Record only between these two calls.
void audio_use_speaker();
void audio_use_mic();

// Call every loop while recording. Hands finished blocks to the pipeline and
// keeps the driver supplied with empty ones. Never blocks.
void audio_pump_mic();

void audio_request_chime(Chime chime, bool enabled);
void audio_pump();
bool audio_busy();

// Queued by the pipeline. Playback uses the same path for the speaker and
// the headphone jack: one I2S stream into the ES8311.
void audio_note_pcm_ready();
