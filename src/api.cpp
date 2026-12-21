#include "api.h"
#include "config.h"
#include <vector>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_task_wdt.h>
#include <Stream.h>

// One big TTS scratch buffer. Allocated once at boot when the heap is
// fresh — PSRAM fragmentation later in the session (WiFi/TLS buffers,
// recording buffer, etc.) made per-call allocations unreliable and
// truncated TTS responses to the first ~1.3 s of audio. Keeping a
// single static buffer sidesteps that entire class of failure. The
// playback path holds onto pointers into this buffer; the next TTS
// call overwrites it, which is fine because replay always plays
// whatever the most recent response was.
static uint8_t* g_ttsScratch    = nullptr;
static size_t   g_ttsScratchCap = 0;

void Api::initBuffers() {
    if (g_ttsScratch) return;
    bool ps = psramFound();
    Serial.printf("[api] initBuffers: psramFound=%d psFree=%u dramFree=%u\n",
                  ps,
                  (unsigned)(ps ? ESP.getFreePsram() : 0),
                  (unsigned)ESP.getFreeHeap());

    if (!ps) {
        // PSRAM is dead this boot. DO NOT fall back to DRAM — a big
        // DRAM scratch buffer starves mbedTLS and we get cascading
        // SSL allocation failures (-32512, -10368) instead of TTS audio.
        // Refusing to allocate makes ttsOpenAI report a clean error and
        // the translation pipeline still works without audio.
        Serial.println("[api] PSRAM unavailable — TTS will be disabled this boot");
        return;
    }

    const size_t psramTargets[] = {1024 * 1024, 768 * 1024, 512 * 1024,
                                   384 * 1024, 256 * 1024};
    for (size_t want : psramTargets) {
        g_ttsScratch = (uint8_t*)heap_caps_malloc(
            want, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (g_ttsScratch) { g_ttsScratchCap = want; break; }
    }
    Serial.printf("[api] TTS scratch: %u bytes (PSRAM) — %.1f s of 24 kHz audio\n",
                  (unsigned)g_ttsScratchCap,
                  (float)g_ttsScratchCap / 48000.0f);
}

// Capturing Stream — used with HTTPClient::writeToStream() to receive
// decoded response bodies. writeToStream() is the only HTTPClient API
// that strips chunked-encoding framing for us; getStreamPtr() exposes
// the raw underlying socket and would leak "117\r\n"-style chunk-size
// prefixes into the body bytes we use.
//
// Backed by g_ttsScratch — fixed size, no allocation in the write path,
// data beyond capacity is dropped (logged once). Real-world OpenAI TTS
// responses for translations come in well under 600 KB.
class BufferStream : public Stream {
public:
    uint8_t* buf  = nullptr;
    size_t   cap  = 0;
    size_t   got  = 0;
    bool     overflowed = false;

    int  available() override { return 0; }
    int  read()      override { return -1; }
    int  peek()      override { return -1; }
    void flush()     override {}

    size_t write(uint8_t b) override { return write(&b, 1); }
    size_t write(const uint8_t* data, size_t n) override {
        if (!buf || cap == 0) return 0;
        if (got + n > cap) {
            // Drop the tail rather than returning 0 — returning 0 makes
            // HTTPClient abort with "Stream write error" and skip the
            // rest of the body, which previously broke chunked-transfer
            // reads halfway through.
            size_t room = cap - got;
            if (room == 0) {
                if (!overflowed) {
                    Serial.printf("[api] BufferStream overflow at %u\n", (unsigned)got);
                    overflowed = true;
                }
                return n;  // pretend success so HTTPClient keeps reading
            }
            memcpy(buf + got, data, room);
            got = cap;
            if (!overflowed) {
                Serial.printf("[api] BufferStream overflow at %u (dropped %u)\n",
                              (unsigned)got, (unsigned)(n - room));
                overflowed = true;
            }
            return n;
        }
        memcpy(buf + got, data, n);
        got += n;
        return n;
    }
};

// Generic JSON-POST that returns binary body. Uses Arduino's HTTPClient
// which handles chunked encoding and TLS correctly — used for TTS where
// the body is a WAV file. Returns HTTP status code, fills *outBuf with a
// malloc'd buffer (caller frees), and *outLen with the byte count.
// On error, *outBuf is null and *outLen is 0; the body (if any text/JSON
// error reply) is returned in *outErrText for diagnostics.
static int httpsPostJsonGetBinary(const char* url, const String& bearer,
                                  const String& jsonBody,
                                  uint8_t** outBuf, size_t* outLen,
                                  String* outErrText) {
    *outBuf = nullptr;
    *outLen = 0;
    if (outErrText) *outErrText = "";

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(HTTP_TIMEOUT_MS / 1000);

    HTTPClient http;
    http.setReuse(false);
    http.setTimeout(HTTP_TIMEOUT_MS);
    if (!http.begin(client, url)) {
        return -1;
    }
    http.addHeader("Authorization", "Bearer " + bearer);
    http.addHeader("Content-Type", "application/json");

    int code = http.POST((uint8_t*)jsonBody.c_str(), jsonBody.length());
    Serial.printf("[api] POST %s -> %d\n", url, code);

    if (code <= 0) {
        Serial.printf("[api] HTTPClient error: %s\n", http.errorToString(code).c_str());
        http.end();
        return code;
    }

    if (code != 200) {
        // Error response — capture the body as text so we can see why.
        if (outErrText) *outErrText = http.getString();
        Serial.printf("[api] err body (%u): %s\n",
                      (unsigned)(outErrText ? outErrText->length() : 0),
                      outErrText ? outErrText->c_str() : "(skipped)");
        http.end();
        return code;
    }

    int contentLen = http.getSize();
    Serial.printf("[api] contentLen=%d scratchCap=%u\n",
                  contentLen, (unsigned)g_ttsScratchCap);

    // Use the static boot-time scratch buffer instead of allocating per
    // call. Reset got=0; we'll overwrite whatever the previous TTS left.
    BufferStream sink;
    sink.buf = g_ttsScratch;
    sink.cap = g_ttsScratchCap;
    sink.got = 0;
    if (!sink.buf) {
        Serial.println("[api] no TTS scratch (PSRAM dead) — skipping TTS");
        http.end();
        if (outErrText) *outErrText = "PSRAM unavailable — power-cycle device";
        return -3;
    }

    int written = http.writeToStream(&sink);
    http.end();
    Serial.printf("[api] writeToStream -> %d, captured %u / %u bytes%s\n",
                  written, (unsigned)sink.got, (unsigned)sink.cap,
                  sink.overflowed ? " [OVERFLOW]" : "");

    if (sink.got == 0) {
        return -2;
    }
    *outBuf = sink.buf;
    *outLen = sink.got;
    return code;
}

// ---------- helpers ----------

static bool isTransient(int code) {
    return code == 0 || code == 408 || code == 429 || (code >= 500 && code < 600);
}

// Shared TLS connection for api.groq.com. STT immediately precedes
// translate, both target the same host — keeping the TLS session alive
// across them saves one full handshake (~500–1000 ms) per translation.
// Lazily reconnects when the server has closed the socket.
//
// The session holds ~50 KB of mbedTLS DRAM. That's affordable while
// the next call is also to Groq, but it has to be torn down before
// ttsOpenAI opens a TLS to a *different* host or mbedTLS runs out of
// memory and the TTS connect fails with -32512 / -10368.
static WiFiClientSecure g_groqClient;
static bool             g_groqClientConfigured = false;

static WiFiClientSecure& groqClient() {
    if (!g_groqClientConfigured) {
        g_groqClient.setInsecure();
        g_groqClient.setTimeout(HTTP_TIMEOUT_MS / 1000);
        g_groqClientConfigured = true;
    }
    if (g_groqClient.connected()) {
        return g_groqClient;
    }
    g_groqClient.stop();
    if (!g_groqClient.connect("api.groq.com", 443)) {
        // mbedTLS may be tight on DRAM because the persistent OpenAI TLS
        // is still up. Close it and retry once.
        ESP_LOGW("api", "groq TLS connect failed, retrying after closeOpenAIClient");
        Api::closeOpenAIClient();
        g_groqClient.connect("api.groq.com", 443);
    }
    return g_groqClient;
}

void Api::closeGroqClient() {
    if (g_groqClientConfigured && g_groqClient.connected()) {
        ESP_LOGI("api", "closing Groq TLS; dramFree before=%u",
                 (unsigned)ESP.getFreeHeap());
        g_groqClient.stop();
        ESP_LOGI("api", "closed Groq TLS; dramFree after=%u",
                 (unsigned)ESP.getFreeHeap());
    } else {
        ESP_LOGI("api", "closeGroqClient: not connected (cfg=%d)",
                 (int)g_groqClientConfigured);
    }
}

// Persistent TLS to api.openai.com — same pattern as groqClient. Held
// alive between TTS calls so back-to-back translations skip the ~900 ms
// TLS handshake.
static WiFiClientSecure g_openaiClient;
static bool             g_openaiClientConfigured = false;

WiFiClientSecure* Api::getOpenAIClient() {
    if (!g_openaiClientConfigured) {
        g_openaiClient.setInsecure();
        g_openaiClient.setTimeout(HTTP_TIMEOUT_MS / 1000);
        g_openaiClientConfigured = true;
    }
    if (g_openaiClient.connected()) {
        return &g_openaiClient;
    }
    g_openaiClient.stop();
    ESP_LOGI("api", "openai TLS connect; dramFree=%u",
             (unsigned)ESP.getFreeHeap());
    if (g_openaiClient.connect("api.openai.com", 443)) {
        return &g_openaiClient;
    }
    // Likely mbedTLS DRAM pressure — close the persistent Groq TLS
    // (~50 KB) and retry once.
    ESP_LOGW("api", "openai TLS connect failed, retrying after closeGroqClient");
    closeGroqClient();
    if (g_openaiClient.connect("api.openai.com", 443)) {
        return &g_openaiClient;
    }
    ESP_LOGE("api", "openai TLS connect failed on retry");
    return nullptr;
}

void Api::closeOpenAIClient() {
    if (g_openaiClientConfigured && g_openaiClient.connected()) {
        ESP_LOGI("api", "closing OpenAI TLS; dramFree before=%u",
                 (unsigned)ESP.getFreeHeap());
        g_openaiClient.stop();
        ESP_LOGI("api", "closed OpenAI TLS; dramFree after=%u",
                 (unsigned)ESP.getFreeHeap());
    }
}

uint8_t* Api::getTtsScratch()    { return g_ttsScratch; }
size_t   Api::getTtsScratchCap() { return g_ttsScratchCap; }

// Read N bytes from the client into a growing sink. Returns true if N bytes
// were read before the timeout.
static bool readN(WiFiClientSecure& client, size_t n,
                  String* body, uint8_t** binBuf, size_t* binCap, size_t* binGot,
                  uint32_t deadline) {
    uint8_t tmp[512];
    while (n > 0) {
        if (millis() > deadline) return false;
        esp_task_wdt_reset();
        int avail = client.available();
        if (avail <= 0) { delay(2); continue; }
        size_t want = min((size_t)avail, min(sizeof(tmp), n));
        int r = client.read(tmp, want);
        if (r <= 0) { delay(2); continue; }
        if (body) {
            // Append as bytes — safe for UTF-8 since we copy raw.
            body->concat((const char*)tmp, r);
        } else {
            if (*binGot + (size_t)r > *binCap) {
                size_t nc = (*binCap == 0 ? 8192 : *binCap * 2);
                while (nc < *binGot + (size_t)r) nc *= 2;
                uint8_t* nb = (uint8_t*)(psramFound()
                    ? heap_caps_realloc(*binBuf, nc, MALLOC_CAP_SPIRAM)
                    : realloc(*binBuf, nc));
                if (!nb) return false;
                *binBuf = nb; *binCap = nc;
            }
            memcpy(*binBuf + *binGot, tmp, r);
            *binGot += r;
        }
        n -= r;
    }
    return true;
}

// Read an HTTP response from `client`. Returns status code (0 on read failure).
// Decodes chunked transfer encoding when the server uses it.
// Fills `body` (text) or `binBody` (binary) depending on which is non-null.
static int readResponse(WiFiClientSecure& client,
                        String* body, uint8_t** binBody, size_t* binLen,
                        uint32_t timeoutMs) {
    uint32_t deadline = millis() + timeoutMs;
    while (!client.available() && client.connected()) {
        if (millis() > deadline) return 0;
        esp_task_wdt_reset();
        delay(5);
    }
    String status = client.readStringUntil('\n');
    int sp1 = status.indexOf(' ');
    int sp2 = status.indexOf(' ', sp1 + 1);
    int code = (sp1 > 0 && sp2 > sp1) ? status.substring(sp1+1, sp2).toInt() : 0;

    int contentLen = -1;
    bool chunked = false;
    while (client.connected()) {
        String h = client.readStringUntil('\n');
        h.trim();
        if (h.length() == 0) break;
        String hl = h; hl.toLowerCase();
        if (hl.startsWith("content-length:")) {
            contentLen = hl.substring(15).toInt();
        } else if (hl.startsWith("transfer-encoding:") && hl.indexOf("chunked") >= 0) {
            chunked = true;
        }
    }

    uint8_t* binBuf = nullptr;
    size_t   binCap = 0;
    size_t   binGot = 0;
    if (binBody) { *binBody = nullptr; *binLen = 0; }
    if (body)    { body->reserve(contentLen > 0 ? contentLen : 1024); }

    if (chunked) {
        while (millis() < deadline) {
            esp_task_wdt_reset();
            String sizeLine = client.readStringUntil('\n');
            sizeLine.trim();
            if (sizeLine.length() == 0) continue;
            int semi = sizeLine.indexOf(';');
            if (semi >= 0) sizeLine = sizeLine.substring(0, semi);
            long chunkSize = strtol(sizeLine.c_str(), nullptr, 16);
            if (chunkSize <= 0) {
                while (client.connected()) {
                    esp_task_wdt_reset();
                    String t = client.readStringUntil('\n');
                    if (t.length() <= 1) break;
                }
                break;
            }
            if (!readN(client, (size_t)chunkSize, body, &binBuf, &binCap, &binGot, deadline)) {
                Serial.printf("[api] chunked: short read at size=%ld\n", chunkSize);
                break;
            }
            client.readStringUntil('\n');
        }
    } else if (contentLen >= 0) {
        readN(client, (size_t)contentLen, body, &binBuf, &binCap, &binGot, deadline);
    } else {
        while ((client.connected() || client.available()) && millis() < deadline) {
            esp_task_wdt_reset();
            int avail = client.available();
            if (avail <= 0) { delay(2); continue; }
            if (!readN(client, (size_t)avail, body, &binBuf, &binCap, &binGot, deadline)) break;
        }
    }

    if (binBody) { *binBody = binBuf; *binLen = binGot; }
    return code;
}

// ---------- Groq Whisper STT (multipart) ----------

Api::STTResult Api::sttGroq(const String& key, const uint8_t* wav, size_t len,
                            bool directTranslate, const String& langCode) {
    STTResult r{false, "", "", ""};
    if (!key.length()) { r.error = "No Groq key"; return r; }

    const char* host = "api.groq.com";
    // directTranslate uses the /translations endpoint (always outputs English,
    // whisper-large-v3 only). Regular transcription uses /transcriptions with
    // the faster turbo model.
    const char* path = directTranslate ? "/openai/v1/audio/translations"
                                       : "/openai/v1/audio/transcriptions";
    // Use the full whisper-large-v3 when a language code is provided (non-English
    // source language). turbo is fine for English-only / Universal mode where the
    // language is obvious; for Czech, Vietnamese etc. the full model is noticeably
    // more accurate, especially with short or accented speech.
    const char* modelName = (directTranslate || langCode.length() > 0)
                            ? "whisper-large-v3"
                            : "whisper-large-v3-turbo";
    const char* boundary = "----TransupterBoundary7c4e2";

    for (int attempt = 0; attempt <= HTTP_RETRIES; attempt++) {
        WiFiClientSecure& client = groqClient();
        if (!client.connected()) {
            r.error = "Connect failed";
            if (attempt < HTTP_RETRIES) { delay(200); continue; }
            return r;
        }

        // Build multipart parts as separate strings; body length = sum.
        String pModel  = String("--") + boundary + "\r\n"
                       + "Content-Disposition: form-data; name=\"model\"\r\n\r\n"
                       + modelName + "\r\n";
        String pRespFmt= String("--") + boundary + "\r\n"
                       + "Content-Disposition: form-data; name=\"response_format\"\r\n\r\n"
                       + "verbose_json\r\n";
        // Language hint: only valid for /transcriptions, not /translations.
        // Tells Whisper the source language so it doesn't have to guess —
        // critical for Czech and other less-common languages.
        String pLang   = "";
        if (!directTranslate && langCode.length() > 0) {
            pLang = String("--") + boundary + "\r\n"
                  + "Content-Disposition: form-data; name=\"language\"\r\n\r\n"
                  + langCode + "\r\n";
        }
        String pFileHd = String("--") + boundary + "\r\n"
                       + "Content-Disposition: form-data; name=\"file\"; filename=\"a.wav\"\r\n"
                       + "Content-Type: audio/wav\r\n\r\n";
        String pTail   = String("\r\n--") + boundary + "--\r\n";

        size_t bodyLen = pModel.length() + pRespFmt.length() + pLang.length()
                       + pFileHd.length() + len + pTail.length();

        client.printf("POST %s HTTP/1.1\r\n", path);
        client.printf("Host: %s\r\n", host);
        client.printf("Authorization: Bearer %s\r\n", key.c_str());
        client.printf("Content-Type: multipart/form-data; boundary=%s\r\n", boundary);
        client.printf("Content-Length: %u\r\n", (unsigned)bodyLen);
        client.print("Connection: keep-alive\r\n\r\n");

        client.print(pModel);
        client.print(pRespFmt);
        if (pLang.length()) client.print(pLang);
        client.print(pFileHd);
        // Stream the WAV in chunks. Feed the watchdog — uploading 30 s of
        // 16-kHz mono PCM is ~960 KB and over a slow link can exceed
        // the 30 s task watchdog by itself.
        size_t sent = 0;
        while (sent < len) {
            esp_task_wdt_reset();
            size_t chunk = min((size_t)2048, len - sent);
            size_t w = client.write(wav + sent, chunk);
            if (w == 0) break;
            sent += w;
        }
        client.print(pTail);

        String body;
        int code = readResponse(client, &body, nullptr, nullptr, HTTP_TIMEOUT_MS);
        // Intentionally do NOT call client.stop() — the connection is
        // pooled via groqClient() and reused by the translate call below.

        if (code == 200) {
            JsonDocument doc;
            DeserializationError err = deserializeJson(doc, body);
            if (err) { r.error = "Bad STT JSON"; return r; }
            r.text         = (const char*)(doc["text"] | "");
            r.detectedLang = (const char*)(doc["language"] | "");
            r.text.trim();
            r.ok = r.text.length() > 0;
            if (!r.ok) r.error = "Empty transcript";
            return r;
        }
        r.error = String("STT HTTP ") + code;
        if (!isTransient(code)) return r;
        if (attempt < HTTP_RETRIES) delay(400 * (attempt + 1));
    }
    return r;
}

// ---------- Groq Llama 3.3 70B (translation) ----------

Api::TranslateResult Api::translateGroq(const String& key, const String& text,
                                        const String& targetLangName) {
    TranslateResult r{false, "", ""};
    if (!key.length()) { r.error = "No Groq key"; return r; }

    const char* host = "api.groq.com";
    const char* path = "/openai/v1/chat/completions";

    // Repeat the target language twice and be explicit that NO other language
    // is acceptable — this prevents the model from drifting to a "nearby"
    // language (e.g. outputting Spanish instead of Czech).
    String sys = "You are a professional translator. Translate the following text into "
               + targetLangName + ". Your response must be in " + targetLangName
               + " only. Output ONLY the translated text with no extra words.";

    JsonDocument req;
    req["model"]       = "llama-3.3-70b-versatile";
    req["max_tokens"]  = 512;
    req["temperature"] = 0.2;
    JsonArray msgs = req["messages"].to<JsonArray>();
    JsonObject sysMsg  = msgs.add<JsonObject>();
    sysMsg["role"]     = "system";
    sysMsg["content"]  = sys;
    JsonObject userMsg = msgs.add<JsonObject>();
    userMsg["role"]    = "user";
    userMsg["content"] = text;

    String body;
    serializeJson(req, body);

    for (int attempt = 0; attempt <= HTTP_RETRIES; attempt++) {
        WiFiClientSecure& client = groqClient();
        if (!client.connected()) {
            r.error = "Connect failed";
            if (attempt < HTTP_RETRIES) { delay(200); continue; }
            return r;
        }
        client.printf("POST %s HTTP/1.1\r\n", path);
        client.printf("Host: %s\r\n", host);
        client.printf("Authorization: Bearer %s\r\n", key.c_str());
        client.print("Content-Type: application/json\r\n");
        client.printf("Content-Length: %u\r\n", (unsigned)body.length());
        client.print("Connection: keep-alive\r\n\r\n");
        client.print(body);

        String resp;
        int code = readResponse(client, &resp, nullptr, nullptr, HTTP_TIMEOUT_MS);
        // Leave the connection pooled — next translation will reuse it.

        if (code == 200) {
            JsonDocument doc;
            DeserializationError err = deserializeJson(doc, resp);
            if (err) {
                Serial.printf("[api] Groq translate JSON err=%s\n", err.c_str());
                Serial.printf("[api] body (%u bytes):\n%s\n",
                              (unsigned)resp.length(), resp.c_str());
                r.error = "Bad MSG JSON";
                return r;
            }
            const char* content = doc["choices"][0]["message"]["content"] | "";
            r.text = String(content);
            r.text.trim();
            r.ok = r.text.length() > 0;
            if (!r.ok) r.error = "Empty translation";
            return r;
        }
        r.error = String("MSG HTTP ") + code;
        if (!isTransient(code)) return r;
        if (attempt < HTTP_RETRIES) delay(400 * (attempt + 1));
    }
    return r;
}

// ---------- Groq chat completions (AI assistant) ----------

Api::ChatResult Api::chatGroq(const String& key, const std::vector<ChatMessage>& messages) {
    ChatResult r{false, "", ""};
    if (!key.length()) { r.error = "No Groq key"; return r; }

    const char* path = "/openai/v1/chat/completions";

    JsonDocument req;
    req["model"]      = "llama-3.3-70b-versatile";
    req["max_tokens"] = 300;
    JsonArray msgs = req["messages"].to<JsonArray>();
    JsonObject sysMsg  = msgs.add<JsonObject>();
    sysMsg["role"]    = "system";
    sysMsg["content"] = "You are a helpful assistant. Keep responses concise and suitable for a small screen.";
    for (const auto& m : messages) {
        JsonObject msg = msgs.add<JsonObject>();
        msg["role"]    = m.role;
        msg["content"] = m.content;
    }

    String body;
    serializeJson(req, body);

    for (int attempt = 0; attempt <= HTTP_RETRIES; attempt++) {
        WiFiClientSecure& client = groqClient();
        if (!client.connected()) {
            r.error = "Connect failed";
            if (attempt < HTTP_RETRIES) { delay(200); continue; }
            return r;
        }
        client.printf("POST %s HTTP/1.1\r\n", path);
        client.printf("Host: %s\r\n", "api.groq.com");
        client.printf("Authorization: Bearer %s\r\n", key.c_str());
        client.print("Content-Type: application/json\r\n");
        client.printf("Content-Length: %u\r\n", (unsigned)body.length());
        client.print("Connection: keep-alive\r\n\r\n");
        client.print(body);

        String resp;
        int code = readResponse(client, &resp, nullptr, nullptr, HTTP_TIMEOUT_MS);

        if (code == 200) {
            JsonDocument doc;
            if (deserializeJson(doc, resp)) { r.error = "Bad JSON"; return r; }
            const char* content = doc["choices"][0]["message"]["content"] | "";
            r.text = String(content);
            r.text.trim();
            r.ok = r.text.length() > 0;
            if (!r.ok) r.error = "Empty response";
            return r;
        }
        r.error = String("Chat HTTP ") + code;
        if (!isTransient(code)) return r;
        if (attempt < HTTP_RETRIES) delay(400 * (attempt + 1));
    }
    return r;
}

Api::ChatResult Api::chatGroq(const String& key, const String& message) {
    std::vector<ChatMessage> msgs;
    msgs.push_back({"user", message});
    return chatGroq(key, msgs);
}

// ---------- Groq PlayAI TTS (English only) ----------

Api::TTSResult Api::ttsGroq(const String& key, const String& text) {
    TTSResult r{false, nullptr, 0, ""};
    if (!key.length()) { r.error = "No Groq key"; return r; }

    JsonDocument req;
    req["model"] = "playai-tts";
    req["voice"] = "Fritz-PlayAI";
    req["input"] = text;

    String body;
    serializeJson(req, body);
    Serial.printf("[api] Groq TTS req: %s\n", body.c_str());

    for (int attempt = 0; attempt <= HTTP_RETRIES; attempt++) {
        uint8_t* bin = nullptr;
        size_t   blen = 0;
        String   errText;
        int code = httpsPostJsonGetBinary(
            "https://api.groq.com/openai/v1/audio/speech",
            key, body, &bin, &blen, &errText);

        if (code == 200 && bin && blen > 44) {
            r.ok = true; r.wav = bin; r.len = blen;
            return r;
        }
        if (bin) free(bin);
        if (errText.length() > 0) {
            String snip = errText.length() > 160 ? errText.substring(0, 160) : errText;
            r.error = String("Groq ") + code + ": " + snip;
        } else {
            r.error = String("TTS HTTP ") + code;
        }
        if (!isTransient(code)) return r;
        if (attempt < HTTP_RETRIES) delay(400 * (attempt + 1));
    }
    return r;
}

// ---------- OpenAI TTS ----------

Api::TTSResult Api::ttsOpenAI(const String& key, const String& text) {
    TTSResult r{false, nullptr, 0, ""};
    if (!key.length()) { r.error = "No OpenAI key"; return r; }

    // mbedTLS can't allocate a second TLS session's buffers while the
    // pooled Groq one is still up. Drop it now — we won't be coming
    // back to Groq until the next translation.
    closeGroqClient();

    JsonDocument req;
    req["model"]           = "tts-1";
    req["voice"]           = "alloy";
    req["input"]           = text;
    req["response_format"] = "wav";

    String body;
    serializeJson(req, body);

    for (int attempt = 0; attempt <= HTTP_RETRIES; attempt++) {
        uint8_t* bin = nullptr;
        size_t   blen = 0;
        String   errText;
        int code = httpsPostJsonGetBinary(
            "https://api.openai.com/v1/audio/speech",
            key, body, &bin, &blen, &errText);

        if (code == 200 && bin && blen > 44) {
            r.ok = true; r.wav = bin; r.len = blen;
            return r;
        }
        if (bin) free(bin);
        if (errText.length() > 0) {
            String snip = errText.length() > 160 ? errText.substring(0, 160) : errText;
            r.error = String("OpenAI ") + code + ": " + snip;
        } else {
            r.error = String("TTS HTTP ") + code;
        }
        if (!isTransient(code)) return r;
        if (attempt < HTTP_RETRIES) delay(400 * (attempt + 1));
    }
    return r;
}
