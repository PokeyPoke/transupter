#include "local_tts.h"
#include "audio.h"
#include <espeak-ng/speak_lib.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// 8 seconds of 22050 Hz mono = 176400 samples = 352 KB — lives in PSRAM.
static constexpr size_t MAX_PCM = 22050 * 8;
static int16_t* s_pcmBuf = nullptr;
static size_t   s_pcmLen = 0;

static int synthCb(short* wav, int numsamples, espeak_EVENT* /*events*/) {
    if (wav && numsamples > 0) {
        size_t copy = numsamples;
        if (s_pcmLen + copy > MAX_PCM) copy = MAX_PCM - s_pcmLen;
        if (copy) {
            memcpy(s_pcmBuf + s_pcmLen, wav, copy * 2);
            s_pcmLen += copy;
        }
    }
    // Keep WDT fed and yield one tick so the WiFi task stays alive.
    esp_task_wdt_reset();
    vTaskDelay(1);
    return 0;
}

static bool s_inited = false;

static void ensureInit() {
    if (s_inited) return;

    s_pcmBuf = (int16_t*)heap_caps_malloc(MAX_PCM * 2,
                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_pcmBuf) return;

    esp_task_wdt_reset();
    LittleFS.begin(false, "/littlefs");
    esp_task_wdt_reset();

    int sr = espeak_Initialize(AUDIO_OUTPUT_RETRIEVAL, 0,
                               "/littlefs/espeak-ng-data", 0);
    esp_task_wdt_reset();
    if (sr < 0) { free(s_pcmBuf); s_pcmBuf = nullptr; return; }

    espeak_SetSynthCallback(synthCb);
    s_inited = true;
}

bool LocalTts::speak(const String& text, const String& langCode) {
    ensureInit();
    if (!s_inited || !s_pcmBuf) return false;

    espeak_SetVoiceByName(langCode.c_str());
    s_pcmLen = 0;

    esp_task_wdt_reset();
    espeak_Synth(text.c_str(), text.length() + 1, 0,
                 POS_CHARACTER, 0, espeakCHARS_UTF8, nullptr, nullptr);
    espeak_Synchronize();
    esp_task_wdt_reset();

    if (!s_pcmLen) return false;

    size_t wavLen = 44 + s_pcmLen * 2;
    uint8_t* wav = (uint8_t*)heap_caps_malloc(wavLen,
                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!wav) wav = (uint8_t*)malloc(wavLen);
    if (!wav) return false;

    Audio::writeWavHeader(wav, 22050, (uint32_t)s_pcmLen);
    memcpy(wav + 44, s_pcmBuf, s_pcmLen * 2);

    bool ok = Audio::playWav(wav, wavLen);
    free(wav);
    return ok;
}
