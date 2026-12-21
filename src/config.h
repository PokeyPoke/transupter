#pragma once
#include <Arduino.h>

// ===== Firmware =====
#define FW_VERSION         "0.1.0"
#define DEVICE_NAME        "Transupter"

// ===== Audio =====
#define SAMPLE_RATE        16000
// 30 s in PSRAM = 960 KB; fits easily in 8 MB. Cap exists because Whisper
// charges per second and the user has to hold the button the whole time.
#define RECORD_MAX_SEC     30
#define RECORD_MAX_SAMPLES (SAMPLE_RATE * RECORD_MAX_SEC)
#define RECORD_DRAM_SEC    3       // fallback if PSRAM missing (~96 KB, leaves ~83 KB for TLS)
#define RECORD_CHUNK       1600    // 100ms

// Volume = digital pre-gain applied before I2S write. OpenAI TTS samples
// peak near -3 dBFS already, so any multiplier > 1 clips every loud
// sample — that's the "transmission from space" static the user heard
// at the previous default of 3. Default 1 keeps audio clean; 2 is the
// max practical setting before clipping artifacts dominate.
#define VOLUME_MIN         1
#define VOLUME_MAX         5
#define VOLUME_DEFAULT     1

// ===== Network =====
#define HTTP_TIMEOUT_MS    20000
#define HTTP_RETRIES       2

// ===== Display =====
#define COL_BG             0x0000
#define COL_FG             0xFFFF
#define COL_DIM            0x7BEF
#define COL_ACCENT         0x07FF   // cyan
#define COL_OK             0x07E0   // green
#define COL_WARN           0xFD20   // amber
#define COL_ERR            0xF800   // red
#define COL_STATUS_BG      0x18C3

// ===== Language pairs =====
struct LangPair {
    char     key;          // 'c','v','u','r','m','j','k','e'
    const char* name;      // "Czech"
    const char* code;      // ISO code for Whisper hint
    const char* claudeName;// "Czech" sent to Claude
    bool universal;        // if true → always EN target
};

static const LangPair LANGS[] = {
    {'c', "Czech",      "cs", "Czech",          false},
    {'v', "Vietnamese", "vi", "Vietnamese",      false},
    {'u', "Ukrainian",  "uk", "Ukrainian",       false},
    {'r', "Russian",    "ru", "Russian",         false},
    {'m', "Mandarin",   "zh", "Mandarin Chinese",false},
    {'j', "Japanese",   "ja", "Japanese",        false},
    {'k', "Korean",     "ko", "Korean",          false},
    {'f', "Flemish",    "nl", "Flemish Dutch",   false},
    {'i', "Italian",   "it", "Italian",         false},
    {'e', "Universal",  "",   "English",         true},
};
static const int LANGS_N = sizeof(LANGS)/sizeof(LANGS[0]);

inline int findLangIdx(char key) {
    for (int i = 0; i < LANGS_N; i++) if (LANGS[i].key == key) return i;
    return -1;
}
