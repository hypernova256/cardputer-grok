// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nova Driscoll

#include "storage.h"

#include <SD.h>
#include <SPI.h>
#include <string.h>

// Pin map from https://docs.m5stack.com/en/core/Cardputer-Adv
// CS G12, MOSI G14, CLK G40, MISO G39.
// The official M5Cardputer SD example uses the Arduino SPI object for these
// pins. The LCD is on a different SPI host, so this does not retarget the panel.
static constexpr int kSdSck = 40;
static constexpr int kSdMiso = 39;
static constexpr int kSdMosi = 14;
static constexpr int kSdCs = 12;

static constexpr char kConfigPath[] = "/cardputer-grok/config.json";
static constexpr char kPrefsPath[] = "/cardputer-grok/prefs.json";

static bool read_file(const char* path, char* dst, size_t cap) {
    File file = SD.open(path, FILE_READ);
    if (!file) {
        return false;
    }
    size_t n = file.read(reinterpret_cast<uint8_t*>(dst), cap - 1);
    file.close();
    dst[n] = 0;
    return true;
}

bool storage_load(AppConfig* cfg, AudioPrefs* prefs, char* err, size_t err_cap) {
    if (err && err_cap) {
        err[0] = 0;
    }
    SPI.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
    if (!SD.begin(kSdCs, SPI, 25000000)) {
        if (err) {
            strncpy(err, "no microSD", err_cap - 1);
            err[err_cap - 1] = 0;
        }
        return false;
    }
    // Holds the file only for the parse, then wiped. Secrets must not linger
    // in a buffer that a later log might dump.
    static char file_buf[4096];
    if (!read_file(kConfigPath, file_buf, sizeof file_buf)) {
        memset(file_buf, 0, sizeof file_buf);
        if (err) {
            strncpy(err, "missing /cardputer-grok/config.json", err_cap - 1);
            err[err_cap - 1] = 0;
        }
        return false;
    }
    bool ok = config_parse(file_buf, cfg, err, err_cap);
    memset(file_buf, 0, sizeof file_buf);
    if (!ok) {
        return false;
    }
    audio_prefs_from_config(cfg, prefs);
    if (read_file(kPrefsPath, file_buf, sizeof file_buf)) {
        AudioPrefs saved;
        if (prefs_parse(file_buf, &saved)) {
            *prefs = saved;
        }
    }
    memset(file_buf, 0, sizeof file_buf);
    return true;
}

bool storage_save_prefs(const AudioPrefs* prefs) {
    if (!prefs) {
        return false;
    }
    SD.mkdir("/cardputer-grok");
    char body[160];
    if (!prefs_format(prefs, body, sizeof body)) {
        return false;
    }
    SD.remove(kPrefsPath);
    File file = SD.open(kPrefsPath, FILE_WRITE);
    if (!file) {
        return false;
    }
    size_t n = strlen(body);
    size_t wrote = file.write(reinterpret_cast<const uint8_t*>(body), n);
    file.close();
    return wrote == n;
}
