// SPDX-License-Identifier: MIT
// Copyright (c) 2026 hypernova256
//
// Sizes shared by the firmware and the native tests. The Stamp-S3A has no
// PSRAM, so these are the memory budget, not suggestions.
//
// This file is not named limits.h. A -I of this directory would shadow the
// C standard <limits.h> and break the Unity test runner.

#pragma once

static constexpr char kFirmwareVersion[] = "0.1.0";

// 16 kHz mono s16le is the STT websocket default. One second is 32 KB.
// A longer ring would crowd the TLS handshake. If Wi-Fi is slow the start
// of a clip is dropped and the UI shows "clip".
static constexpr int kMicRateHz = 16000;
static constexpr int kMicRingSamples = 16000;

// PCM queued for the speaker while TTS is downloading. 8 KB is 250 ms at
// 16 kHz, enough to hide a single TCP stall without holding the reply.
static constexpr int kPcmQueueBytes = 8192;

static constexpr int kMaxTaskText = 140;
static constexpr int kMaxPending = 6;
static constexpr int kHistoryTurns = 4;
static constexpr int kHistoryChars = 180;
static constexpr int kTtsMaxChars = 320;
static constexpr int kReplyChars = 320;
// One ntfy line, and the message inside it. The reply is JSON inside JSON, so
// a quote or newline costs up to four bytes in the line. A longer line is cut,
// not dropped: the id and the start of the text are at the front, and only
// kReplyChars of the text are shown.
static constexpr int kNtfyLineChars = 2560;
static constexpr int kNtfyBodyChars = 1024;
static constexpr int kScrollCols = 40;
static constexpr int kChatMaxTokens = 100;

// Below this, mbedTLS usually cannot finish a handshake. The firmware
// refuses a new TLS job instead of resetting. Not a measured watermark.
static constexpr int kMinFreeHeapForTls = 40000;
