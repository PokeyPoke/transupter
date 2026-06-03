#pragma once
#include <Arduino.h>

namespace Audio {
    // Call once at startup, after M5Cardputer.begin().
    // Establishes the Cardputer-official mic-default state:
    //   Speaker.setVolume(255); Speaker.end(); Mic.begin();
    // Matches the official examples/Basic/mic_wav_record example, which is
    // the only sequence M5Unified reliably restores from on Cardputer.
    void initAudioStack();

    // Play a short tone via M5.Speaker. Internally switches mic→speaker and
    // back so the device is mic-ready when the function returns.
    void beep(uint32_t hz, uint32_t durMs);

    // Human-readable explanation of what happened in the last playWav call.
    // Set whether playWav succeeded or failed, so main.cpp can put it in
    // the result-screen footer when no audio came out.
    extern String lastPlayInfo;
    enum RecordStatus {
        REC_OK,          // wav/len populated
        REC_TOO_SHORT,   // user released before useful audio — silent no-op
        REC_OOM,         // could not allocate buffer
        REC_MIC_INIT,    // Mic.begin() returned false
        REC_MIC_READ,    // Mic.record() failed on first chunk — couldn't capture anything
    };

    // Fills *out_wav with a malloc'd WAV blob (caller frees) when REC_OK is returned.
    // recordWhile callback is polled between chunks; recording stops when it returns false
    // or when RECORD_MAX_SAMPLES is reached.
    RecordStatus record(bool (*recordWhile)(uint32_t recordedSamples),
                        uint8_t** out_wav, size_t* out_len,
                        uint32_t* out_samples);

    // Play a WAV blob through the speaker. Returns true on success.
    bool playWav(const uint8_t* wav, size_t len);

    // Stream-fetch the OpenAI TTS response straight into the speaker's I2S
    // output, no large response buffer needed. Required when PSRAM is dead
    // and there's nowhere to land a multi-hundred-KB WAV. If `cacheBuf` is
    // non-null, also mirrors PCM samples into it (up to `cacheCap` bytes)
    // so the result can be replayed via playWav.
    bool playTtsStream(const String& openaiKey, const String& text,
                       uint8_t* cacheBuf, size_t cacheCap,
                       size_t* outCacheLen);

    // Build a minimal 44-byte WAV header for 16-bit PCM mono at given rate.
    void writeWavHeader(uint8_t* hdr, uint32_t rate, uint32_t numSamples);
}
