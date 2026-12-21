#pragma once
#include <Arduino.h>

class WiFiClientSecure;

namespace Api {
    // Reserve a large PSRAM (or DRAM-fallback) scratch buffer up front,
    // when the heap is unfragmented. Used by ttsOpenAI for the response
    // body. Call once at boot, before WiFi has chewed up PSRAM.
    void initBuffers();

    // Tear down the pooled Groq TLS connection. The persistent socket
    // holds ~50 KB of DRAM that mbedTLS needs free before it can open a
    // separate TLS session to api.openai.com. ttsOpenAI calls this
    // automatically; exposed here in case other code paths want to free
    // DRAM proactively.
    void closeGroqClient();

    // Persistent TLS connection for api.openai.com (TTS). Returns a
    // pointer to the shared client, connected and ready to send. Reuses
    // the existing socket across calls so back-to-back translations
    // avoid the ~900 ms TLS handshake. Returns nullptr if the connect
    // failed (including after one retry with the Groq TLS freed).
    WiFiClientSecure* getOpenAIClient();
    void closeOpenAIClient();

    // Optional replay-cache buffer reserved at boot. Audio::playTtsStream
    // mirrors PCM samples into this if non-null so the user can hit 'p'
    // to replay the latest clip without a second TTS round-trip.
    uint8_t* getTtsScratch();
    size_t   getTtsScratchCap();

    struct STTResult {
        bool   ok;
        String text;
        String detectedLang;  // ISO code, e.g. "en", "cs"
        String error;
    };

    struct TranslateResult {
        bool   ok;
        String text;
        String error;
    };

    struct TTSResult {
        bool   ok;
        uint8_t* wav;   // points into the static scratch buffer; do NOT free
        size_t   len;
        String error;
    };

    // Whisper STT via Groq.
    // directTranslate=true  → /audio/translations endpoint, whisper-large-v3,
    //                          output is always English (skips a translateGroq() call).
    // langCode (e.g. "cs")  → passed as the `language` field so Whisper doesn't
    //                          have to guess the source language; dramatically
    //                          improves accuracy for non-English inputs.
    STTResult sttGroq(const String& key, const uint8_t* wav, size_t len,
                      bool directTranslate = false, const String& langCode = "");

    // Translation via Groq (Llama 3.3 70B). Same Groq key as Whisper STT.
    TranslateResult translateGroq(const String& key, const String& text,
                                  const String& targetLangName);

    // TTS via OpenAI tts-1 — best multilingual coverage. Used as fallback
    // for non-English target languages.
    TTSResult ttsOpenAI(const String& key, const String& text);

    // TTS via Groq PlayAI — English voices only. Use when target=English.
    TTSResult ttsGroq(const String& key, const String& text);

    struct ChatResult { bool ok; String text; String error; };
    struct ChatMessage { String role; String content; };  // role: "user" or "assistant"

    // Chat completion via Groq (Llama 3.3 70B). Multi-turn: pass full history.
    ChatResult chatGroq(const String& key, const std::vector<ChatMessage>& messages);

    // Single-turn convenience wrapper.
    ChatResult chatGroq(const String& key, const String& message);
}
