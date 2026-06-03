// Audio layer for Transupter.
//
// Recording: M5Cardputer.Mic (works reliably).
// Playback: raw ESP-IDF I2S1 TX driver. The bundled M5Unified Speaker class
// on this firmware build does NOT recover after M5.Mic.begin() — earlier
// tones via M5.Speaker.tone/playRaw produced no audio after a single mic
// cycle, while raw I2S1 reliably drives the NS4168 amp. Pin mapping and
// magnification are taken from M5Unified.cpp:2219-2226:
//   BCLK = 41, WS = 43, DATA = 42, i2s_port = I2S_NUM_1, magnification = 16.

#include "audio.h"
#include "api.h"
#include "config.h"
#include "settings.h"
#include <M5Cardputer.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <esp_log.h>
#include <driver/i2s.h>     // legacy I2S API — this toolchain has no i2s_std.h
#include <math.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>

// Use ESP_LOG instead of Serial.print: the user's monitor is showing
// log_e/log_i lines but somehow eating Serial.print output (USB CDC
// buffering quirk on this build), so all streaming diagnostics route
// through the IDF logging system which we KNOW reaches the monitor.
static const char* ASTAG = "audio-stream";

static const i2s_port_t SPK_I2S       = I2S_NUM_1;
static const int        PIN_SPK_BCLK  = 41;
static const int        PIN_SPK_LRCK  = 43;
static const int        PIN_SPK_DOUT  = 42;

static bool     s_rawInstalled = false;
static uint32_t s_rawRate      = 0;

String Audio::lastPlayInfo;

static void w32(uint8_t* b, uint32_t v) { b[0]=v; b[1]=v>>8; b[2]=v>>16; b[3]=v>>24; }
static void w16(uint8_t* b, uint16_t v) { b[0]=v; b[1]=v>>8; }

void Audio::writeWavHeader(uint8_t* hdr, uint32_t rate, uint32_t numSamples) {
    uint32_t dataBytes = numSamples * 2;
    memcpy(hdr, "RIFF", 4);     w32(hdr+4, 36 + dataBytes);
    memcpy(hdr+8, "WAVE", 4);   memcpy(hdr+12, "fmt ", 4);
    w32(hdr+16, 16); w16(hdr+20, 1); w16(hdr+22, 1);
    w32(hdr+24, rate); w32(hdr+28, rate*2);
    w16(hdr+32, 2); w16(hdr+34, 16);
    memcpy(hdr+36, "data", 4);  w32(hdr+40, dataBytes);
}

static bool rawSpkInstall(uint32_t rate) {
    // No early-return fast path. Anyone calling Speaker.end() in between
    // (e.g. Audio::record's mic switch) silently uninstalls I2S_NUM_1
    // without updating our s_rawInstalled flag — so we always tear down
    // and reinstall fresh. Cheap and correct.
    M5Cardputer.Speaker.end();
    i2s_driver_uninstall(SPK_I2S);   // harmless if not installed
    s_rawInstalled = false;
    delay(20);

    i2s_config_t cfg = {};
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX);
    cfg.sample_rate = rate;
    cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    cfg.communication_format = (i2s_comm_format_t)I2S_COMM_FORMAT_STAND_I2S;
    cfg.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    // 8 × 256-sample buffers — the size that was working when the
    // buffered playWav path produced clean audio. Bumping dma_buf_len
    // to 1024 caused the legacy I2S driver to slow playback drastically
    // (likely an internal clock-divider edge case in IDF 4.4). Network
    // jitter in the streaming path is already absorbed by the chunked
    // read buffer + TLS read buffer, so 85 ms of DMA headroom is fine.
    cfg.dma_buf_count = 8;
    cfg.dma_buf_len   = 256;
    cfg.use_apll = false;
    cfg.tx_desc_auto_clear = true;
    cfg.fixed_mclk = 0;

    esp_err_t err = i2s_driver_install(SPK_I2S, &cfg, 0, nullptr);
    if (err != ESP_OK) {
        Serial.printf("[audio] i2s_driver_install: 0x%x\n", err);
        s_rawInstalled = false;
        return false;
    }
    i2s_pin_config_t pin = {};
    pin.mck_io_num   = I2S_PIN_NO_CHANGE;
    pin.bck_io_num   = PIN_SPK_BCLK;
    pin.ws_io_num    = PIN_SPK_LRCK;
    pin.data_out_num = PIN_SPK_DOUT;
    pin.data_in_num  = I2S_PIN_NO_CHANGE;
    err = i2s_set_pin(SPK_I2S, &pin);
    if (err != ESP_OK) {
        Serial.printf("[audio] i2s_set_pin: 0x%x\n", err);
        i2s_driver_uninstall(SPK_I2S);
        s_rawInstalled = false;
        return false;
    }
    i2s_zero_dma_buffer(SPK_I2S);
    s_rawInstalled = true;
    s_rawRate = rate;
    Serial.printf("[audio] raw I2S install ok rate=%u\n", (unsigned)rate);
    return true;
}

static void rawSpkWriteMono(const int16_t* pcm, size_t samples, int gain) {
    if (!s_rawInstalled) return;
    // Idempotent — re-arms the I2S clock if a previous playWav called
    // i2s_stop() to silence the amp's idle hash.
    i2s_start(SPK_I2S);
    const size_t CHUNK = 256;
    int16_t stereo[CHUNK * 2];
    size_t done = 0;
    while (done < samples) {
        size_t n = (samples - done < CHUNK) ? (samples - done) : CHUNK;
        for (size_t i = 0; i < n; i++) {
            int32_t s = (int32_t)pcm[done + i] * gain;
            if (s >  32767) s =  32767;
            if (s < -32768) s = -32768;
            int16_t v = (int16_t)s;
            stereo[i * 2]     = v;
            stereo[i * 2 + 1] = v;
        }
        size_t written = 0;
        i2s_write(SPK_I2S, stereo, n * 2 * sizeof(int16_t),
                  &written, portMAX_DELAY);
        done += n;
        // Long TTS clips block here for many seconds. Without this the
        // 30-second task watchdog set in main.cpp fires mid-playback,
        // abort()ing without ever reaching i2s_stop() — that's the
        // "TTS → static → reboot" we were seeing.
        esp_task_wdt_reset();
    }
}

static void rawSpkTone(uint32_t hz, uint32_t durMs) {
    if (!s_rawInstalled) return;
    const size_t TBUF = 256;
    int16_t buf[TBUF];
    size_t total = (s_rawRate * durMs) / 1000;
    float phase = 0;
    float step  = 2.0f * (float)M_PI * (float)hz / (float)s_rawRate;
    size_t done = 0;
    while (done < total) {
        size_t n = (total - done < TBUF) ? (total - done) : TBUF;
        for (size_t i = 0; i < n; i++) {
            buf[i] = (int16_t)(sinf(phase) * 16000.0f);
            phase += step;
            if (phase > 2 * (float)M_PI) phase -= 2 * (float)M_PI;
        }
        rawSpkWriteMono(buf, n, 1);
        done += n;
    }
}

void Audio::initAudioStack() {
    M5Cardputer.Speaker.setVolume(255);
    M5Cardputer.Speaker.end();
    M5Cardputer.Mic.begin();
    Serial.println("[audio] init: speaker ended, mic begun");
}

void Audio::beep(uint32_t hz, uint32_t durMs) {
    // If raw I2S is up (post-record), use it. Otherwise drive M5.Speaker
    // briefly, and ALWAYS end() afterwards so I2S_NUM_1 is released before
    // anyone else (rawSpkInstall, future record) tries to claim it.
    if (s_rawInstalled) {
        rawSpkTone(hz, durMs);
    } else {
        M5Cardputer.Speaker.begin();
        M5Cardputer.Speaker.setVolume(255);
        M5Cardputer.Speaker.tone(hz, durMs);
        uint32_t t0 = millis();
        while (M5Cardputer.Speaker.isPlaying() && millis() - t0 < durMs + 200) {
            delay(1);
        }
        M5Cardputer.Speaker.end();
    }
}

Audio::RecordStatus Audio::record(bool (*recordWhile)(uint32_t),
                                  uint8_t** out_wav, size_t* out_len,
                                  uint32_t* out_samples) {
    *out_wav = nullptr;
    *out_len = 0;
    *out_samples = 0;

    bool psram = psramFound();
    Serial.printf("[audio] psramFound=%d psFree=%u heapFree=%u largest=%u\n",
                  psram,
                  (unsigned)(psram ? ESP.getFreePsram() : 0),
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap());

    struct Attempt { const char* label; uint32_t samples; uint32_t caps; };
    // Cap at 3 s (96 KB). Larger buffers leave < 50 KB for TLS which
    // causes consistent SSL -32512 failures on every other recording.
    // 3 s is ample for any real translation phrase.
    Attempt attempts[] = {
        {"dram-3s",  SAMPLE_RATE * RECORD_DRAM_SEC,  MALLOC_CAP_8BIT},
        {"dram-1s",  SAMPLE_RATE,                    MALLOC_CAP_8BIT},
    };
    uint8_t* buf = nullptr;
    uint32_t maxSamples = 0;
    size_t   bufBytes   = 0;
    for (auto& a : attempts) {
        if ((a.caps & MALLOC_CAP_SPIRAM) && !psram) continue;
        bufBytes = 44 + a.samples * 2;
        buf = (uint8_t*)heap_caps_malloc(bufBytes, a.caps);
        Serial.printf("[audio] alloc %s (%u B): %s\n",
                      a.label, (unsigned)bufBytes, buf ? "ok" : "FAILED");
        if (buf) { maxSamples = a.samples; break; }
    }
    if (!buf) return REC_OOM;

    int16_t* pcm = (int16_t*)(buf + 44);

    if (!M5Cardputer.Mic.isEnabled()) {
        // Speaker.end() also uninstalls I2S_NUM_1 — clear our flag so the
        // post-record rawSpkInstall does a fresh install instead of a
        // no-op fast-path.
        M5Cardputer.Speaker.end();
        s_rawInstalled = false;
        if (!M5Cardputer.Mic.begin()) {
            Serial.println("[audio] Mic.begin failed");
            free(buf);
            return REC_MIC_INIT;
        }
    }

    uint32_t recorded = 0;
    bool firstChunkFailed = false;
    while (recorded < maxSamples) {
        uint32_t want = min((uint32_t)RECORD_CHUNK, maxSamples - recorded);
        if (!M5Cardputer.Mic.record(pcm + recorded, want, SAMPLE_RATE)) {
            Serial.printf("[audio] Mic.record failed at %u\n", (unsigned)recorded);
            if (recorded == 0) firstChunkFailed = true;
            break;
        }
        uint32_t waitStart = millis();
        while (M5Cardputer.Mic.isRecording()) {
            if (millis() - waitStart > 1000) break;
            delay(1);
        }
        recorded += want;
        // Long recordings (up to 30 s) outrun the task watchdog
        // (configured at 30 s in main.cpp) — feed it every chunk.
        esp_task_wdt_reset();
        if (!recordWhile(recorded)) break;
    }

    // Tear mic down, bring raw I2S TX up so subsequent beeps + TTS playback
    // can drive the speaker.
    M5Cardputer.Mic.end();
    rawSpkInstall(24000);
    Serial.printf("[audio] recorded %u samples\n", (unsigned)recorded);

    if (firstChunkFailed) { free(buf); return REC_MIC_READ; }
    if (recorded < SAMPLE_RATE / 10) { free(buf); return REC_TOO_SHORT; }

    writeWavHeader(buf, SAMPLE_RATE, recorded);
    *out_wav = buf;
    *out_len = 44 + recorded * 2;
    *out_samples = recorded;
    return REC_OK;
}

bool Audio::playWav(const uint8_t* wav, size_t len) {
    lastPlayInfo = "";
    Serial.printf("[audio] playWav len=%u\n", (unsigned)len);
    if (!wav || len < 44) {
        lastPlayInfo = String("WAV too small (") + (unsigned)len + ")";
        return false;
    }

    char hex[64];
    char ascii[32];
    int ho = 0, ao = 0;
    int peek = (int)len < 16 ? (int)len : 16;
    for (int k = 0; k < peek; k++) {
        ho += snprintf(hex + ho, sizeof(hex) - ho, "%02x ", wav[k]);
        char c = (char)wav[k];
        ascii[ao++] = (c >= 32 && c < 127) ? c : '.';
    }
    ascii[ao] = 0;
    Serial.printf("[audio] first %d bytes: %s | %s\n", peek, hex, ascii);

    if (memcmp(wav, "RIFF", 4) != 0 || memcmp(wav+8, "WAVE", 4) != 0) {
        lastPlayInfo = String("Not WAV. ascii=[") + ascii + "] hex=" + hex;
        Serial.println("[audio] playWav: not RIFF/WAVE");
        return false;
    }

    uint32_t rate = 24000;
    uint16_t bits = 16;
    uint16_t channels = 1;
    size_t   dataOff = 0;
    size_t   dataLen = 0;
    size_t p = 12;
    while (p + 8 <= len) {
        const char* id = (const char*)(wav + p);
        uint32_t sz = wav[p+4] | (wav[p+5]<<8) | (wav[p+6]<<16) | (wav[p+7]<<24);
        if (memcmp(id, "fmt ", 4) == 0 && p + 8 + sz <= len) {
            channels = wav[p+10] | (wav[p+11]<<8);
            rate     = wav[p+12] | (wav[p+13]<<8) | (wav[p+14]<<16) | (wav[p+15]<<24);
            bits     = wav[p+22] | (wav[p+23]<<8);
        } else if (memcmp(id, "data", 4) == 0) {
            dataOff = p + 8;
            dataLen = sz;
            break;
        }
        p += 8 + sz + (sz & 1);
    }
    Serial.printf("[audio] WAV rate=%u bits=%u ch=%u dataLen=%u dataOff=%u\n",
                  (unsigned)rate, (unsigned)bits, (unsigned)channels,
                  (unsigned)dataLen, (unsigned)dataOff);

    if (!dataOff || bits != 16) {
        lastPlayInfo = String("Bad WAV: dataOff=") + (unsigned)dataOff
                     + " dataLen=" + (unsigned)dataLen
                     + " bits=" + (unsigned)bits;
        return false;
    }
    // OpenAI's tts-1 WAV response uses a streaming-style header with the
    // data-chunk size set to 0xFFFFFFFE (or sometimes 0) because the body
    // length isn't known when the header is emitted. The naive cap
    //   dataOff + dataLen > len
    // overflows uint32 in that case and leaves dataLen huge — we then read
    // past the WAV buffer into adjacent PSRAM (the source recording, then
    // uninitialized RAM, eventually ROM at 0x40000000) which is what was
    // causing the "Czech → static → English voice → static → crash"
    // symptom. Always derive the real data length from what we actually
    // have on hand.
    if (dataLen == 0 || dataLen > len - dataOff) {
        dataLen = len - dataOff;
    }

    if (!rawSpkInstall(rate)) {
        lastPlayInfo = String("I2S install failed (rate=") + (unsigned)rate + ")";
        return false;
    }
    float durSec = (float)(dataLen / 2) / (float)rate;
    lastPlayInfo = String("rate=") + (unsigned)rate
                 + " bits=" + (unsigned)bits
                 + " ch=" + (unsigned)channels
                 + " dataLen=" + (unsigned)dataLen
                 + " dur=" + String(durSec, 2) + "s";
    if (durSec < 3.0f) {
        lastPlayInfo += " [TRUNCATED?]";
    }

    // Pre-roll with silence so the amp's first sample doesn't pop after
    // the I2S clock has been stopped between calls.
    {
        const size_t SBUF = 256;
        int16_t silence[SBUF] = {0};
        size_t pre = (rate * 40) / 1000;  // 40 ms preroll
        size_t done = 0;
        while (done < pre) {
            size_t n = (pre - done < SBUF) ? (pre - done) : SBUF;
            rawSpkWriteMono(silence, n, 1);
            done += n;
        }
    }

    // Real TTS WAV.
    Serial.printf("[audio] real WAV: %u samples @ %u Hz (%.2fs)\n",
                  (unsigned)(dataLen / 2), (unsigned)rate,
                  (float)(dataLen / 2) / (float)rate);
    const int16_t* pcm = (const int16_t*)(wav + dataOff);
    size_t totalSamples = dataLen / 2;
    // Volume is a digital pre-gain (1 = clean original, ~3 = loud-but-clean,
    // 5 = clipped for emphasis). User-adjustable via ;/. on the idle screen.
    const int kTtsGain = Settings::getVolume();
    if (channels == 2) {
        const size_t MB = 1024;
        int16_t mono[MB];
        size_t pairs = totalSamples / 2;
        size_t done = 0;
        while (done < pairs) {
            size_t n = (pairs - done < MB) ? (pairs - done) : MB;
            for (size_t i = 0; i < n; i++) {
                int32_t l = pcm[(done + i) * 2];
                int32_t r = pcm[(done + i) * 2 + 1];
                mono[i] = (int16_t)((l + r) / 2);
            }
            rawSpkWriteMono(mono, n, kTtsGain);
            done += n;
        }
    } else {
        rawSpkWriteMono(pcm, totalSamples, kTtsGain);
    }

    // Drain DMA with silence — we only need a bit more than the DMA
    // queue depth (~85 ms with 8 × 256-sample buffers) to be safe. The
    // 500 ms previous value added a full half-second of dead air after
    // every clip for no audible benefit.
    {
        const size_t SBUF = 256;
        int16_t silence[SBUF] = {0};
        size_t silenceSamples = (rate * 80) / 1000;   // 80 ms
        size_t done = 0;
        while (done < silenceSamples) {
            size_t n = (silenceSamples - done < SBUF) ? (silenceSamples - done) : SBUF;
            rawSpkWriteMono(silence, n, 1);
            done += n;
        }
    }
    delay(40);
    i2s_stop(SPK_I2S);
    i2s_zero_dma_buffer(SPK_I2S);

    Serial.println("[audio] playWav done");
    return true;
}

// ---------------------------------------------------------------------------
// Streaming TTS: download response body directly into I2S as bytes arrive.
//
// Memory-hostile path. The buffered ttsOpenAI() approach needs a multi-
// hundred-KB scratch buffer in PSRAM; this one needs essentially nothing
// beyond the TLS context and a 1 KB read buffer in DRAM. Use it when
// PSRAM init failed and we have nowhere to land a full WAV blob.
// ---------------------------------------------------------------------------

// Gap-based read: returns true if a line arrived before `gapMs` of
// network silence. Absolute deadline doesn't make sense for the
// streaming path because feed() blocks on I2S playback (real-time
// rate-limited) and a 15 s clip would burn the whole budget while
// playing back legitimately.
static bool readLine(WiFiClientSecure& c, String& out, uint32_t gapMs) {
    out = "";
    uint32_t lastActivity = millis();
    while (millis() - lastActivity < gapMs) {
        esp_task_wdt_reset();
        int avail = c.available();
        if (avail <= 0) {
            if (!c.connected() && c.available() <= 0) return false;
            delay(2);
            continue;
        }
        int b = c.read();
        if (b < 0) continue;
        lastActivity = millis();
        if (b == '\n') return true;
        if (b != '\r') out += (char)b;
    }
    return false;
}

// Drain N bytes off `c`, feeding each chunk through `feed(buf, n)`.
// Bounded by a *gap* timeout (time since last byte), not an absolute
// deadline — the feeder blocks on I2S playback so absolute deadlines
// trigger spurious "timeout" failures during legitimate long clips.
static bool drainToFeeder(WiFiClientSecure& c, size_t n, uint32_t gapMs,
                          std::function<void(const uint8_t*, size_t)> feed) {
    uint8_t buf[1024];
    uint32_t lastActivity = millis();
    while (n > 0) {
        esp_task_wdt_reset();
        int avail = c.available();
        if (avail <= 0) {
            if (millis() - lastActivity > gapMs) return false;
            if (!c.connected() && c.available() <= 0) return false;
            delay(2);
            continue;
        }
        size_t want = n < sizeof(buf) ? n : sizeof(buf);
        if ((size_t)avail < want) want = avail;
        int r = c.read(buf, want);
        if (r <= 0) { delay(2); continue; }
        lastActivity = millis();
        feed(buf, (size_t)r);
        n -= r;
    }
    return n == 0;
}

bool Audio::playTtsStream(const String& openaiKey, const String& text,
                          uint8_t* cacheBuf, size_t cacheCap,
                          size_t* outCacheLen) {
    lastPlayInfo = "";
    if (outCacheLen) *outCacheLen = 0;
    ESP_LOGI(ASTAG, "BEGIN: textLen=%u dramFree=%u",
             (unsigned)text.length(), (unsigned)ESP.getFreeHeap());
    if (!openaiKey.length()) { lastPlayInfo = "no OpenAI key"; return false; }

    // Use the persistent OpenAI client (skips ~900 ms TLS handshake on
    // repeated calls within ~60 s). getOpenAIClient handles the retry
    // with closeGroqClient if DRAM is too tight for the handshake.
    WiFiClientSecure* clientPtr = Api::getOpenAIClient();
    if (!clientPtr) {
        ESP_LOGE(ASTAG, "no OpenAI client");
        lastPlayInfo = "connect failed";
        return false;
    }
    WiFiClientSecure& client = *clientPtr;
    ESP_LOGI(ASTAG, "TLS ready (reuse=%d), sending POST...", (int)client.connected());

    JsonDocument req;
    req["model"]           = "tts-1";
    req["voice"]           = "alloy";
    req["input"]           = text;
    req["response_format"] = "wav";
    // Faster speech = shorter audio = smaller response = faster download
    // and playback. 1.25 is noticeably snappy but still clearly natural;
    // bump toward 1.5+ if "robotic" is the goal.
    req["speed"]           = 1.25;
    String body;
    serializeJson(req, body);

    client.print("POST /v1/audio/speech HTTP/1.1\r\n");
    client.print("Host: api.openai.com\r\n");
    client.printf("Authorization: Bearer %s\r\n", openaiKey.c_str());
    client.print("Content-Type: application/json\r\n");
    client.printf("Content-Length: %u\r\n", (unsigned)body.length());
    client.print("Connection: keep-alive\r\n\r\n");
    client.print(body);

    // Gap timeout — if the network goes silent for this long, give up.
    // Generous because TLS handshake + first byte after server-side
    // synthesis can take several seconds for a long phrase.
    const uint32_t GAP_MS = 8000;
    String line;
    if (!readLine(client, line, GAP_MS)) { lastPlayInfo = "no status"; client.stop(); return false; }
    int sp1 = line.indexOf(' ');
    int sp2 = line.indexOf(' ', sp1 + 1);
    int code = (sp1 > 0 && sp2 > sp1) ? line.substring(sp1 + 1, sp2).toInt() : 0;

    int contentLen = -1;
    bool chunked = false;
    while (readLine(client, line, GAP_MS)) {
        if (line.length() == 0) break;
        String hl = line; hl.toLowerCase();
        if (hl.startsWith("content-length:")) contentLen = hl.substring(15).toInt();
        else if (hl.startsWith("transfer-encoding:") && hl.indexOf("chunked") >= 0) chunked = true;
    }

    if (code != 200) {
        String err;
        uint8_t b[256]; int n = 0; uint32_t until = millis() + 500;
        while (millis() < until && err.length() < 200) {
            if (client.available() <= 0) { delay(2); continue; }
            n = client.read(b, sizeof(b));
            if (n > 0) err.concat((char*)b, n);
        }
        ESP_LOGE(ASTAG, "HTTP %d: %s", code, err.c_str());
        lastPlayInfo = String("HTTP ") + code;
        // Don't stop — let the persistent client survive for retry.
        return false;
    }

    ESP_LOGI(ASTAG, "HTTP 200, chunked=%d contentLen=%d", chunked, contentLen);

    // Buffer-and-play strategy: the user's WiFi/TLS path delivers ~16 KB/s
    // but real-time playback needs 48 KB/s, so direct streaming to I2S
    // underruns constantly and `tx_desc_auto_clear` isn't reliably
    // clearing the last DMA buffer — that's the "static / slow / alien
    // voice" sound. Instead, buffer the whole response body to DRAM,
    // then hand it to playWav which plays cleanly from memory.
    //
    // 96 KB fits easily in the ~157 KB of DRAM we have after
    // closeGroqClient and holds ~2 seconds of 24 kHz mono 16-bit audio,
    // which is enough for every translation phrase I've seen in the logs.
    const size_t sizes[] = {96 * 1024, 64 * 1024, 48 * 1024, 32 * 1024};
    uint8_t* tmpBuf = nullptr;
    size_t   tmpCap = 0;
    for (size_t want : sizes) {
        tmpBuf = (uint8_t*)heap_caps_malloc(want, MALLOC_CAP_8BIT);
        if (tmpBuf) { tmpCap = want; break; }
    }
    if (!tmpBuf) {
        ESP_LOGE(ASTAG, "no DRAM available for TTS scratch");
        lastPlayInfo = "no DRAM";
        client.stop();
        return false;
    }
    ESP_LOGI(ASTAG, "DRAM scratch: %u bytes (dramFree now=%u)",
             (unsigned)tmpCap, (unsigned)ESP.getFreeHeap());

    size_t   tmpGot      = 0;
    bool     overflowed  = false;
    size_t   cacheGot    = 0;

    auto feed = [&](const uint8_t* data, size_t n) {
        // Append to DRAM scratch (capped).
        if (tmpGot < tmpCap) {
            size_t room = tmpCap - tmpGot;
            size_t take = n < room ? n : room;
            memcpy(tmpBuf + tmpGot, data, take);
            tmpGot += take;
            if (take < n && !overflowed) {
                ESP_LOGW(ASTAG, "DRAM scratch full at %u; dropping tail",
                         (unsigned)tmpGot);
                overflowed = true;
            }
        } else if (!overflowed) {
            ESP_LOGW(ASTAG, "DRAM scratch full; dropping tail");
            overflowed = true;
        }

        // Mirror into PSRAM replay cache if available.
        if (cacheBuf && cacheGot < cacheCap) {
            size_t room = cacheCap - cacheGot;
            size_t take = n < room ? n : room;
            memcpy(cacheBuf + cacheGot, data, take);
            cacheGot += take;
        }
    };

    bool ok = true;
    if (chunked) {
        while (true) {
            esp_task_wdt_reset();
            String sz;
            if (!readLine(client, sz, GAP_MS)) { ok = false; break; }
            sz.trim();
            int semi = sz.indexOf(';');
            if (semi >= 0) sz = sz.substring(0, semi);
            long chunkSize = strtol(sz.c_str(), nullptr, 16);
            if (chunkSize <= 0) {
                while (readLine(client, sz, GAP_MS)) {
                    if (sz.length() == 0) break;
                }
                break;
            }
            if (!drainToFeeder(client, (size_t)chunkSize, GAP_MS, feed)) {
                Serial.printf("[audio-stream] short chunk read at size=%ld\n", chunkSize);
                ok = false;
                break;
            }
            String t;
            readLine(client, t, GAP_MS);
        }
    } else if (contentLen > 0) {
        ok = drainToFeeder(client, (size_t)contentLen, GAP_MS, feed);
    } else {
        // Read until disconnect.
        uint32_t lastActivity = millis();
        while (client.connected() || client.available()) {
            esp_task_wdt_reset();
            int avail = client.available();
            if (avail <= 0) {
                if (millis() - lastActivity > GAP_MS) break;
                delay(2);
                continue;
            }
            if (!drainToFeeder(client, (size_t)avail, GAP_MS, feed)) { ok = false; break; }
            lastActivity = millis();
        }
    }
    // Don't stop — the connection is pooled in Api::getOpenAIClient
    // and reused on the next TTS call.
    ESP_LOGI(ASTAG, "download done: %u bytes captured (dramFree=%u)%s",
             (unsigned)tmpGot, (unsigned)ESP.getFreeHeap(),
             overflowed ? " [OVERFLOW]" : "");

    if (tmpGot < 44) {
        ESP_LOGE(ASTAG, "short body, no WAV");
        free(tmpBuf);
        lastPlayInfo = "short body";
        return false;
    }

    // Hand the buffered WAV to playWav. It already has correct chunk
    // parsing, channel handling, and never underruns because all data
    // is resident in DRAM.
    bool played = playWav(tmpBuf, tmpGot);
    free(tmpBuf);
    ESP_LOGI(ASTAG, "playWav -> %d (%s)", (int)played, lastPlayInfo.c_str());

    if (outCacheLen) *outCacheLen = cacheGot;
    return played;
}
