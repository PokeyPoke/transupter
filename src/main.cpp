// Transupter — pocket voice translator + AI chat for the M5Stack Cardputer.
//
// Flow: pick language → hold side button to record → release →
//       Groq Whisper STT → Llama translate → OpenAI TTS → speak.

#include <M5Cardputer.h>
#include <WiFi.h>
#include <esp_task_wdt.h>
#include <esp_system.h>
#include <esp_log.h>
#include <time.h>
#include <vector>

#include "config.h"
#include "settings.h"
#include "wifi_mgr.h"
#include "audio.h"
#include "api.h"
#include "display_ui.h"
#include "history.h"
#include "portal.h"
#include "espnow_hud.h"

// ===== Globals =====
static int      g_langIdx  = 0;
static int      g_tileIdx  = 0;   // navigation cursor (0–7), separate from selected lang
static uint32_t g_recordStart = 0;
static String   g_errMsg;
static uint32_t g_errShownAt = 0;

// Last TTS audio cached for instant replay via 'p'. Lives in PSRAM and is
// freed when the next successful translation overwrites it.
static uint8_t* g_lastTTS    = nullptr;
static size_t   g_lastTTSLen = 0;

// ===== Helpers =====
static void showError(const String& m) {
    g_errMsg = m;
    g_errShownAt = millis();
    UI::drawError(m);
}

static bool sideHeld() {
    M5Cardputer.update();
    return M5Cardputer.BtnA.isPressed();
}

// Hold-to-record callbacks. Both update the recording screen and return
// true while the trigger is still held (false = stop recording).

// Side button: foreign language recording.
static bool sideStillHeldRec(uint32_t recordedSamples) {
    M5Cardputer.update();
    uint32_t sec = (millis() - g_recordStart) / 1000;
    UI::drawRecording(sec, recordedSamples, LANGS[g_langIdx].name);
    return !M5Cardputer.BtnA.wasReleased();
}

// Side button in AI chat mode.
static bool chatStillHeldRec(uint32_t recordedSamples) {
    M5Cardputer.update();
    uint32_t sec = (millis() - g_recordStart) / 1000;
    UI::drawRecording(sec, recordedSamples, "AI Chat");
    return !M5Cardputer.BtnA.wasReleased();
}

// Spacebar: English recording.
static bool spaceStillHeldRec(uint32_t recordedSamples) {
    M5Cardputer.update();
    uint32_t sec = (millis() - g_recordStart) / 1000;
    UI::drawRecording(sec, recordedSamples, "English");
    auto s = M5Cardputer.Keyboard.keysState();
    // Some keyboard firmware builds represent spacebar as ' ' in word;
    // others leave word empty and only set isPressed(). Accept both.
    bool spaceInWord = !s.word.empty() && s.word[0] == ' ';
    bool anyKeyHeld  = M5Cardputer.Keyboard.isPressed();
    Serial.printf("[kb] spaceRec: word[0]=%d isPressed=%d\n",
                  s.word.empty() ? -1 : (int)s.word[0], (int)anyKeyHeld);
    return spaceInWord || anyKeyHeld;
}

// Rising-edge detector for the Fn modifier. Cannot rely on
// Keyboard::isPressed() — modifier-only presses don't populate hid_keys,
// so isPressed() stays false when Fn is pressed alone. Poll keysState().fn
// directly and track the previous value.
static bool fnEdge() {
    static bool prev = false;
    bool now = M5Cardputer.Keyboard.keysState().fn;
    bool edge = now && !prev;
    prev = now;
    return edge;
}

// Rising-edge detector for one of the language-pair letter keys.
// Polls keysState().word directly; works without isChange()/isPressed() gating.
static char letterEdge() {
    static char prev = 0;
    auto s = M5Cardputer.Keyboard.keysState();
    char now = 0;
    if (!s.word.empty()) {
        now = s.word[0];
        if (now >= 'A' && now <= 'Z') now = now - 'A' + 'a';
    }
    char out = (now && now != prev && findLangIdx(now) >= 0) ? now : 0;
    prev = now;
    return out;
}

// Rising-edge detector for the replay key ('p'). Independent prev tracker
// so it doesn't interact with letterEdge's state.
static bool replayKeyEdge() {
    static char prev = 0;
    auto s = M5Cardputer.Keyboard.keysState();
    char now = 0;
    if (!s.word.empty()) {
        now = s.word[0];
        if (now >= 'A' && now <= 'Z') now = now - 'A' + 'a';
    }
    bool edge = (now == 'p' && prev != 'p');
    prev = now;
    return edge;
}

static void replayLastTTS() {
    if (!g_lastTTS || g_lastTTSLen == 0) return;
    Audio::playWav(g_lastTTS, g_lastTTSLen);
}

// Rising-edge detector for tile cursor navigation.
// ';' or ',' = prev tile (−1), '.' or '/' = next tile (+1).
static int tileNavEdge() {
    static char prev = 0;
    auto s = M5Cardputer.Keyboard.keysState();
    char now = s.word.empty() ? 0 : s.word[0];
    int  out = 0;
    if (now != prev) {
        if (now == ';' || now == ',') out = -1;
        else if (now == '.' || now == '/') out = +1;
    }
    prev = now;
    return out;
}

static bool escPressed() {
    if (!M5Cardputer.Keyboard.isChange()) return false;
    if (!M5Cardputer.Keyboard.isPressed()) return false;
    auto s = M5Cardputer.Keyboard.keysState();
    return s.del || (s.opt /* opt is mapped to esc on some firmwares */);
}

static bool enterPressed() {
    if (!M5Cardputer.Keyboard.isChange()) return false;
    if (!M5Cardputer.Keyboard.isPressed()) return false;
    auto s = M5Cardputer.Keyboard.keysState();
    return s.enter;
}

// ===== Forward decls =====
static void doIdle();
static void doRecord(bool toEnglish = true);
static void doTranslate(uint8_t* wav, size_t len, bool toEnglish = true);
static void doTranslateText(const String& text);
static void doResult(const String& src, const String& dst);
static void doAiChat();
static void doUtilitiesMenu();
static void doHistory();
static void doInfo();
static void firstBoot();

// ===== Boot =====
void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.fillScreen(COL_BG);

    Serial.printf("\n[boot] %s %s\n", DEVICE_NAME, FW_VERSION);
    Serial.printf("[boot] psramFound=%d psSize=%u psFree=%u heap=%u/%u\n",
                  psramFound(),
                  (unsigned)ESP.getPsramSize(),
                  (unsigned)ESP.getFreePsram(),
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getHeapSize());

    // PSRAM is not accessible via standard PlatformIO libs on this device.
    // Recording uses DRAM fallback: 3s in HUD Mode, up to 6s in Translate Mode.
    Serial.printf("[boot] psramFound=%d\n", (int)psramFound());

    // Startup beep removed.

    // Reserve the TTS scratch buffer FIRST, before Mic.begin / WiFi / TLS
    // start fragmenting heap. We need a contiguous ~1 MB chunk; later in
    // boot we reliably get only a few tens of KB.
    Api::initBuffers();

    // Hand control of the audio stack to the official Cardputer pattern:
    // Speaker.end() then Mic.begin(). After this, every record→playback
    // cycle uses Speaker.begin()/Speaker.end() with strict ordering.
    Audio::initAudioStack();

    Settings::begin();
    History::begin();
    UI::begin();

    WifiMgr::begin();

    // Watchdog: reboot if the loop hangs for > 30s.
    esp_task_wdt_init(30, true);
    esp_task_wdt_add(NULL);

    g_langIdx = findLangIdx(Settings::getLangKey());
    if (g_langIdx < 0) g_langIdx = 0;
    g_tileIdx = g_langIdx;

    firstBoot();

    // NTP best-effort
    if (WifiMgr::isConnected()) {
        configTime(0, 0, "pool.ntp.org");
        setenv("TZ", "UTC0", 1);
        tzset();
    }
}

// ── Keyboard text entry ───────────────────────────────────────────────────────

static String readLine(const char* title, bool mask) {
    String buf = "";
    UI::drawTextEntry(title, buf, mask);
    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) {
            delay(20); continue;
        }
        auto s = M5Cardputer.Keyboard.keysState();
        if (s.enter) break;
        if (s.del) { if (buf.length()) buf.remove(buf.length() - 1); else break; }
        for (char c : s.word) if (c >= 0x20 && buf.length() < 63) buf += c;
        UI::drawTextEntry(title, buf, mask);
        delay(20);
    }
    return buf;
}

// ── WiFi AP scanner + selector ────────────────────────────────────────────────

static void drawApList(const String* ssids, const int* rssis,
                       const bool* secure, const bool* saved, int count, int sel) {
    auto& d = M5Cardputer.Display;
    const int ITEM_H = 15, LIST_Y = 18, W = d.width(), H = d.height();
    const int VISIBLE = (H - LIST_Y - 12) / ITEM_H;

    d.fillScreen(COL_BG);
    d.fillRect(0, 0, W, LIST_Y, COL_STATUS_BG);
    d.setTextSize(1);
    d.setTextColor(COL_ACCENT, COL_STATUS_BG);
    d.setCursor(4, 5); d.print("WiFi  ;=up  .=dn  Ent=select  Del=cancel");

    int first = max(0, min(sel - VISIBLE / 2, count - VISIBLE));
    first = max(0, first);

    for (int i = first; i < first + VISIBLE && i < count; i++) {
        int y = LIST_Y + (i - first) * ITEM_H;
        bool isSel = (i == sel);
        uint32_t rowBg = isSel ? COL_ACCENT : COL_BG;
        d.fillRect(0, y, W, ITEM_H, rowBg);
        d.setTextColor(isSel ? COL_BG : COL_FG, rowBg);
        d.setCursor(4, y + 4);
        d.print(isSel ? ">" : " ");
        // Saved-network marker
        if (saved[i]) {
            d.setTextColor(isSel ? COL_BG : COL_OK, rowBg);
            d.print("*");
        } else {
            d.print(" ");
        }
        d.setTextColor(isSel ? COL_BG : COL_FG, rowBg);
        String name = ssids[i].length() > 20 ? ssids[i].substring(0, 20) : ssids[i];
        d.print(" "); d.print(name);
        // RSSI
        char rstr[8]; snprintf(rstr, sizeof(rstr), "%d", rssis[i]);
        d.setTextColor(COL_DIM, rowBg);
        d.setCursor(W - 72, y + 4); d.print(rstr);
        // Security
        d.setTextColor(secure[i] ? COL_WARN : COL_OK, rowBg);
        d.setCursor(W - 30, y + 4); d.print(secure[i] ? "SEC" : "OPN");
    }
    d.setTextColor(COL_DIM, COL_BG);
    d.setCursor(4, H - 10); d.print("scroll: ;/.  *=saved");
}

// Scan for APs and let user pick one + enter password.
// Returns false if cancelled. On success saves to Settings and connects.
static bool doWifiSelect() {
    UI::drawProcessing("Scanning networks...");

    // ESP-NOW must be stopped and WiFi disconnected before scanning;
    // otherwise the radio is busy and scanNetworks() returns 0 or -1.
    EspNowHud::stop();
    WiFi.disconnect(true);
    delay(300);

    int n = -1;
    for (int attempt = 0; attempt < 3 && n <= 0; attempt++) {
        if (attempt > 0) { UI::drawProcessing("Retrying scan..."); delay(500); }
        n = WiFi.scanNetworks();
    }
    if (n <= 0) { UI::drawProcessing("No networks found"); delay(1500); return false; }

    const int MAX_AP = 16;
    int count = min(n, MAX_AP);
    String ssids[MAX_AP]; int rssis[MAX_AP]; bool secure[MAX_AP]; bool saved[MAX_AP];
    int savedCount = Settings::getSavedNetworkCount();
    for (int i = 0; i < count; i++) {
        ssids[i]  = WiFi.SSID(i);
        rssis[i]  = WiFi.RSSI(i);
        secure[i] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
        saved[i]  = false;
        for (int j = 0; j < savedCount; j++) {
            if (Settings::getSavedNetwork(j).ssid == ssids[i]) { saved[i] = true; break; }
        }
    }
    WiFi.scanDelete();

    // Navigate list
    int sel = 0;
    drawApList(ssids, rssis, secure, saved, count, sel);
    String chosen = "";
    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) {
            delay(20); continue;
        }
        auto s = M5Cardputer.Keyboard.keysState();
        if (s.del) return false;
        for (char k : s.word) {
            if (k == ';' || k == ',') { sel = (sel - 1 + count) % count; drawApList(ssids, rssis, secure, saved, count, sel); }
            if (k == '.' || k == '/') { sel = (sel + 1) % count;         drawApList(ssids, rssis, secure, saved, count, sel); }
        }
        if (s.enter) { chosen = ssids[sel]; break; }
        delay(20);
    }

    // Saved network: skip password entry, use stored credential.
    String pass = "";
    if (saved[sel]) {
        for (int j = 0; j < savedCount; j++) {
            auto c = Settings::getSavedNetwork(j);
            if (c.ssid == chosen) { pass = c.pass; break; }
        }
        Settings::addSavedNetwork(chosen, pass);  // refresh (no-op if unchanged)
    } else {
        // New network — prompt for password.
        bool showPass = true;
        String title = "Pass: " + chosen;
        UI::drawTextEntry(title.c_str(), pass, !showPass);
        while (true) {
            esp_task_wdt_reset();
            M5Cardputer.update();
            if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) {
                delay(20); continue;
            }
            auto s = M5Cardputer.Keyboard.keysState();
            if (s.enter) break;
            if (s.opt) { showPass = !showPass; }
            if (s.del) { if (pass.length()) pass.remove(pass.length() - 1); else return false; }
            for (char c : s.word) if (c >= 0x20 && pass.length() < 63) pass += c;
            UI::drawTextEntry(title.c_str(), pass, !showPass);
            delay(20);
        }
        Settings::addSavedNetwork(chosen, pass);
    }
    UI::drawProcessing("Connecting WiFi...");
    WifiMgr::connect();
    if (WifiMgr::isConnected()) EspNowHud::begin();
    return WifiMgr::isConnected();
}

static void firstBoot() {
    // WiFi — prefer keyboard entry over web portal for mobile hotspot use
    if (Settings::hasWifi()) {
        UI::drawProcessing("Connecting WiFi...");
        WifiMgr::connect();
    }
    if (!WifiMgr::isConnected()) doWifiSelect();

    // Keys
    if (!Settings::hasAllKeys()) {
        Portal::run("keys", []() {
            M5Cardputer.update();
            return M5Cardputer.Keyboard.isChange() &&
                   M5Cardputer.Keyboard.isPressed() &&
                   M5Cardputer.Keyboard.keysState().del;
        });
    }

    // Start ESP-NOW broadcaster now that WiFi channel is known.
    // BLE/ANCS init happens after mode select in setup().
    if (WifiMgr::isConnected()) EspNowHud::begin();
}

// ===== Main idle loop =====
void loop() {
    esp_task_wdt_reset();

    // Periodic hello beacon so T-Display can auto-discover WiFi channel
    static uint32_t lastHello = 0;
    if (WifiMgr::isConnected() && millis() - lastHello >= 1000) {
        lastHello = millis();
        EspNowHud::sendHello();
    }

    M5Cardputer.update();

    // Auto-dismiss error popup
    if (g_errMsg.length() && millis() - g_errShownAt > 2000) {
        g_errMsg = "";
        UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
    }

    // Side button: record foreign language → English.
    if (M5Cardputer.BtnA.wasPressed()) {
        doRecord(true);
        return;
    }

    // Spacebar: record English → selected foreign language.
    if (!LANGS[g_langIdx].universal) {
        static bool spacePrev = false;
        auto sk = M5Cardputer.Keyboard.keysState();
        bool spaceNow = !sk.word.empty() && sk.word[0] == ' ';
        bool spaceJustPressed = spaceNow && !spacePrev;
        spacePrev = spaceNow;
        if (spaceJustPressed) {
            doRecord(false);
            return;
        }
    }

    // Language change via letter shortcut
    char ch = letterEdge();
    if (ch) {
        int idx = findLangIdx(ch);
        if (idx >= 0) {
            g_langIdx = idx;
            g_tileIdx = idx;
            Settings::setLangKey(ch);
            UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
        }
    }

    // Fn → translate utilities menu
    if (fnEdge()) {
        doUtilitiesMenu();
        UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
    }

    // 'p' → replay last TTS
    if (replayKeyEdge() && g_lastTTS) replayLastTTS();

    // ';' / '.' → move tile cursor
    int dn = tileNavEdge();
    if (dn) {
        g_tileIdx = (g_tileIdx + dn + LANGS_N) % LANGS_N;
        UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
    }

    // Enter → select language at cursor
    if (enterPressed()) {
        g_langIdx = g_tileIdx;
        Settings::setLangKey(LANGS[g_langIdx].key);
        UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
    }

    // Periodic status bar refresh
    static uint32_t lastBar = 0;
    if (millis() - lastBar > 4000) {
        lastBar = millis();
        char barLabel[32];
        if (WifiMgr::isConnected())
            snprintf(barLabel, sizeof(barLabel), "Transupter ch%d", WiFi.channel());
        else
            snprintf(barLabel, sizeof(barLabel), "Transupter");
        UI::drawStatusBar(barLabel);
    }

    // Draw on first tick
    static bool drewIdle = false;
    if (!drewIdle) { drewIdle = true; UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx); }

    delay(20);
}

// Stage beeps were diagnostic; removed because every Speaker↔Mic transition
// pops the amp and stacked up to four pops per translation. Visual feedback
// (Recording / Processing screens) is sufficient.
static inline void stageBeep(int) {}

// ===== Record =====
static void doRecord(bool toEnglish) {
    Serial.printf("[main] doRecord start toEnglish=%d\n", (int)toEnglish);
    // Free TLS client DRAM (~50 KB each) before allocating the recording
    // buffer. After a translation, both clients may be open; without this
    // the 96 KB DRAM recording buffer fails and falls back to 1 s minimum.
    Api::closeGroqClient();
    Api::closeOpenAIClient();
    stageBeep(660);
    g_recordStart = millis();
    // toEnglish=true  → recording foreign language via side button
    // toEnglish=false → recording English via spacebar
    UI::drawRecording(0, 0, toEnglish ? LANGS[g_langIdx].name : "English");

    uint8_t* wav = nullptr;
    size_t   len = 0;
    uint32_t samples = 0;

    Audio::RecordStatus rs = Audio::record(
        toEnglish ? sideStillHeldRec : spaceStillHeldRec,
        &wav, &len, &samples);
    g_recordStart = 0;

    switch (rs) {
        case Audio::REC_OK:
            stageBeep(770);   // stage 2: post-record
            break;
        case Audio::REC_TOO_SHORT:
            UI::drawIdle(LANGS[g_langIdx].name);
            return;
        case Audio::REC_OOM:
            showError("Out of memory");
            return;
        case Audio::REC_MIC_INIT:
            showError("Mic init failed");
            return;
        case Audio::REC_MIC_READ:
            showError("Mic read failed");
            return;
    }

    if (samples < SAMPLE_RATE / 2) {
        free(wav);
        showError("Too short — try again");
        return;
    }

    // doTranslate takes ownership of wav and frees it after STT.
    doTranslate(wav, len, toEnglish);
}

// ===== Pipeline =====
// Takes ownership of `wav` and frees it as soon as STT is done with it —
// don't hold the 96 KB recording buffer in DRAM through translate + TTS,
// or mbedTLS can't find a contiguous block for its handshake state on
// the next cycle.
static void doTranslate(uint8_t* wav, size_t len, bool toEnglish) {
    if (!WifiMgr::isConnected()) {
        UI::drawProcessing("Reconnecting WiFi...");
        if (!WifiMgr::connect(8000)) {
            free(wav);
            showError("No WiFi");
            return;
        }
    }

    // Single "Working..." overlay covers STT + translate. The two
    // phases run back-to-back over the same Groq TLS session, so the
    // extra "Translating..." redraw was just a flicker.
    UI::drawProcessing("Working...");

    const LangPair& pair = LANGS[g_langIdx];

    // Direction is now explicit — no runtime language detection.
    //   toEnglish=true  (side button): foreign audio → whisper transcription
    //                                  with language hint → Llama → English.
    //                                  Universal mode uses /translations endpoint.
    //   toEnglish=false (spacebar):    English audio → Llama → foreign language.
    bool   directTranslate;
    String langCode, targetName;
    if (toEnglish) {
        directTranslate = pair.universal;          // v3 /translations for Universal
        langCode        = pair.universal ? "" : pair.code;  // "cs" etc.
        targetName      = "English";
    } else {
        directTranslate = false;
        langCode        = "en";
        targetName      = pair.claudeName;         // "Czech" etc.
    }

    ESP_LOGI("main", "direction: toEn=%d srcLang=%s target=%s direct=%d",
             (int)toEnglish, langCode.c_str(), targetName.c_str(), (int)directTranslate);
    ESP_LOGI("main", "STT request: wav=%u bytes dramFree=%u",
             (unsigned)len, (unsigned)ESP.getFreeHeap());
    esp_task_wdt_reset();
    auto stt = Api::sttGroq(Settings::getGroqKey(), wav, len, directTranslate, langCode);
    esp_task_wdt_reset();
    // Recording bytes are done — release the 96 KB DRAM buffer right
    // now so translate + TTS have headroom for TLS allocations.
    free(wav);
    wav = nullptr;
    ESP_LOGI("main", "wav freed; dramFree=%u", (unsigned)ESP.getFreeHeap());
    if (!stt.ok) {
        ESP_LOGE("main", "STT failed: %s", stt.error.c_str());
        // Passively update internet indicator: connect failures = no internet;
        // other errors (400, 500) mean the server was reached so internet is up.
        if (stt.error.indexOf("Connect") >= 0) WifiMgr::setInternetOk(false);
        showError(stt.error.length() ? stt.error : "STT failed");
        return;
    }
    WifiMgr::setInternetOk(true);  // reached Groq = internet confirmed
    ESP_LOGI("main", "STT ok lang=%s textLen=%u",
             stt.detectedLang.c_str(), (unsigned)stt.text.length());
    stageBeep(990);   // stage 3: post-STT

    String translatedText;
    if (directTranslate) {
        translatedText = stt.text;  // Whisper /translations already output English
    } else {
        ESP_LOGI("main", "Translate -> %s", targetName.c_str());
        esp_task_wdt_reset();
        auto tr = Api::translateGroq(Settings::getGroqKey(), stt.text, targetName);
        esp_task_wdt_reset();
        if (!tr.ok) {
            ESP_LOGE("main", "Translate failed: %s", tr.error.c_str());
            showError(tr.error.length() ? tr.error : "Translate failed");
            return;
        }
        translatedText = tr.text;
    }

    // Show the result as soon as we have it — TTS HTTP runs in the
    // background of the user's reading.
    UI::drawResult(stt.text, translatedText);
    EspNowHud::send(stt.text, translatedText);
    if (!toEnglish) {
        delay(25);  // gap after TRANSLATION triple-send before HUD_FOREIGN
        EspNowHud::sendForeign(translatedText);
    }
    History::append(pair.key, stt.text, translatedText);

    // TTS — skipped in silent mode or when foreignTtsOnly and output is English.
    bool skipTts = Settings::getSilentMode()
                || (Settings::getForeignTtsOnly() && toEnglish);
    if (!skipTts) {
        {
            ESP_LOGI("main", "TTS stream via OpenAI; textLen=%u dramFree=%u psFree=%u",
                     (unsigned)translatedText.length(),
                     (unsigned)ESP.getFreeHeap(),
                     (unsigned)(psramFound() ? ESP.getFreePsram() : 0));
            esp_task_wdt_reset();
            size_t   cacheLen = 0;
            uint8_t* cacheBuf = Api::getTtsScratch();
            size_t   cacheCap = Api::getTtsScratchCap();
            bool spoke = Audio::playTtsStream(Settings::getOpenAIKey(), translatedText,
                                              cacheBuf, cacheCap, &cacheLen);
            esp_task_wdt_reset();
            if (spoke) {
                if (cacheBuf && cacheLen > 0) {
                    g_lastTTS    = cacheBuf;
                    g_lastTTSLen = cacheLen;
                } else {
                    g_lastTTS    = nullptr;
                    g_lastTTSLen = 0;
                }
            } else {
                String foot = "(no audio) " + Audio::lastPlayInfo;
                UI::drawResult(stt.text, translatedText, foot.c_str());
            }
        }
    }

    // Stay on the result until the user does something. BtnA chains
    // directly into a new recording so back-to-back translations don't
    // need a trip through the idle screen. 'p' replays the cached audio.
    // Any other keyboard press dismisses to idle. No timeout.
    while (true) {
        M5Cardputer.update();
        if (M5Cardputer.BtnA.isPressed()) {
            doRecord(true);   // side button chains into foreign→English
            return;
        }
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            char c = s.word.empty() ? 0 : s.word[0];
            if (c == 'p' || c == 'P') {
                replayLastTTS();
                continue;
            }
            if (c == ' ') {
                doRecord(false);  // spacebar → English→foreign recording
                return;
            }
            break;
        }
        delay(20);
        esp_task_wdt_reset();
    }
    UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
}

// ===== Utilities =====
// Translate typed text directly — skips recording + Whisper entirely.
static void doTranslateText(const String& text) {
    if (!WifiMgr::isConnected()) {
        UI::drawProcessing("Reconnecting WiFi...");
        if (!WifiMgr::connect(8000)) { showError("No WiFi"); return; }
    }
    const LangPair& pair = LANGS[g_langIdx];
    // Text input: user types foreign text → always translate to English.
    const String targetName = "English";

    UI::drawProcessing("Translating...");
    esp_task_wdt_reset();
    auto tr = Api::translateGroq(Settings::getGroqKey(), text, targetName);
    esp_task_wdt_reset();
    if (!tr.ok) { showError(tr.error.length() ? tr.error : "Translate failed"); return; }

    UI::drawResult(text, tr.text);
    EspNowHud::send(text, tr.text);
    History::append(pair.key, text, tr.text);

    // TTS — text input always produces English; skip if silent or foreignTtsOnly.
    if (!Settings::getSilentMode() && !Settings::getForeignTtsOnly()) {
        esp_task_wdt_reset();
        size_t   cacheLen = 0;
        uint8_t* cacheBuf = Api::getTtsScratch();
        size_t   cacheCap = Api::getTtsScratchCap();
        bool spoke = Audio::playTtsStream(Settings::getOpenAIKey(), tr.text,
                                          cacheBuf, cacheCap, &cacheLen);
        if (spoke && cacheBuf && cacheLen > 0) {
            g_lastTTS    = cacheBuf;
            g_lastTTSLen = cacheLen;
        }
        esp_task_wdt_reset();
    }

    while (true) {
        M5Cardputer.update();
        if (M5Cardputer.BtnA.wasPressed()) { doRecord(); return; }
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            char c = s.word.empty() ? 0 : s.word[0];
            if (c == 'p' || c == 'P') { replayLastTTS(); continue; }
            break;
        }
        delay(20);
        esp_task_wdt_reset();
    }
}

static void doTypeInput() {
    String text = readLine("Type text to translate:", false);
    if (!text.length()) return;
    doTranslateText(text);
    UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
}

static void doVolumeMenu() {
    auto redraw = []() {
        int  v      = Settings::getVolume();
        bool silent = Settings::getSilentMode();
        bool fto    = Settings::getForeignTtsOnly();
        const char* ttsLabel = silent ? "OFF (HUD only)" : (fto ? "Foreign only" : "Both");
        char buf[160];
        snprintf(buf, sizeof buf,
                 "Vol: %d/%d   ;=dn .=up\nAudio: %s   ENT=toggle\nTTS: %s   F=toggle\nDEL=back",
                 v, VOLUME_MAX, silent ? "OFF" : "ON", ttsLabel);
        UI::drawSettingsPage("Audio", buf);
    };
    redraw();
    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) {
            delay(20); continue;
        }
        auto s = M5Cardputer.Keyboard.keysState();
        if (s.del || s.opt) return;
        if (s.enter) {
            Settings::setSilentMode(!Settings::getSilentMode());
            redraw();
            delay(20); continue;
        }
        for (char k : s.word) {
            if (k == '.' || k == '/') { Settings::setVolume(Settings::getVolume() + 1); redraw(); }
            if (k == ';' || k == ',') { Settings::setVolume(Settings::getVolume() - 1); redraw(); }
            if (k == 'f' || k == 'F') { Settings::setForeignTtsOnly(!Settings::getForeignTtsOnly()); redraw(); }
        }
        delay(20);
    }
}

static void doAiChat() {
    using Msg = Api::ChatMessage;
    std::vector<Msg> history;

    auto redraw = [&]() {
        if (history.size() >= 2) {
            UI::drawChatResponse(history[history.size() - 2].content,
                                 history[history.size() - 1].content);
        } else {
            UI::drawChatResponse("", "Ready — BtnA=voice  type=ask  DEL=exit");
        }
    };

    auto sendQuestion = [&](const String& question) {
        if (!WifiMgr::isConnected()) {
            UI::drawProcessing("Reconnecting WiFi...");
            if (!WifiMgr::connect(8000)) { showError("No WiFi"); redraw(); return; }
        }
        history.push_back({"user", question});
        while (history.size() > 10) history.erase(history.begin());
        UI::drawProcessing("Thinking...");
        esp_task_wdt_reset();
        auto r = Api::chatGroq(Settings::getGroqKey(), history);
        esp_task_wdt_reset();
        if (!r.ok) {
            history.pop_back();
            showError(r.error.length() ? r.error : "Chat failed");
        } else {
            history.push_back({"assistant", r.text});
        }
        redraw();
    };

    redraw();

    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();

        if (M5Cardputer.BtnA.wasPressed()) {
            Api::closeGroqClient();
            Api::closeOpenAIClient();
            stageBeep(660);
            g_recordStart = millis();
            UI::drawRecording(0, 0, "AI Chat");
            uint8_t* wav = nullptr;
            size_t   len = 0;
            uint32_t samples = 0;
            auto rs = Audio::record(chatStillHeldRec, &wav, &len, &samples);
            g_recordStart = 0;
            if (rs != Audio::REC_OK) {
                if (wav) free(wav);
                if (rs != Audio::REC_TOO_SHORT) showError("Record failed");
                redraw();
                continue;
            }
            stageBeep(770);
            UI::drawProcessing("Transcribing...");
            esp_task_wdt_reset();
            auto stt = Api::sttGroq(Settings::getGroqKey(), wav, len, false, "");
            free(wav);
            esp_task_wdt_reset();
            if (!stt.ok) { showError(stt.error.length() ? stt.error : "STT failed"); redraw(); continue; }
            sendQuestion(stt.text);
            continue;
        }

        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            if (s.del) break;
            String question = readLine("Ask:", false);
            if (question.length()) sendQuestion(question);
            else redraw();
            continue;
        }

        delay(20);
    }

    UI::drawIdle(LANGS[g_langIdx].name, g_tileIdx);
}

static void doUtilitiesMenu() {
    const char* items[] = {
        "AI Chat",
        "Type Input",
        "History",
        "WiFi Setup",
        "API Keys",
        "Audio",
        "Device Info",
        "Clear History",
    };
    int n = sizeof(items)/sizeof(items[0]);
    int sel = 0;
    UI::drawUtilMenu(items, n, sel);

    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            if (s.del) return;
            for (char k : s.word) {
                if (k == ';' || k == ',') { sel = (sel - 1 + n) % n; UI::drawUtilMenu(items, n, sel); }
                if (k == '.' || k == '/') { sel = (sel + 1) % n;     UI::drawUtilMenu(items, n, sel); }
            }
            if (s.enter) {
                switch (sel) {
                    case 0: doAiChat(); return;
                    case 1: doTypeInput(); return;
                    case 2: doHistory();   UI::drawUtilMenu(items, n, sel); break;
                    case 3: doWifiSelect(); UI::drawUtilMenu(items, n, sel); break;
                    case 4: Portal::run("keys", [](){ M5Cardputer.update();
                              return M5Cardputer.Keyboard.isChange()
                                  && M5Cardputer.Keyboard.isPressed()
                                  && M5Cardputer.Keyboard.keysState().del; });
                            UI::drawUtilMenu(items, n, sel); break;
                    case 5: doVolumeMenu(); UI::drawUtilMenu(items, n, sel); break;
                    case 6: doInfo(); UI::drawUtilMenu(items, n, sel); break;
                    case 7: {
                            UI::drawProcessing("Clear all history?\nENT=yes  DEL=cancel");
                            bool confirmed = false;
                            while (true) {
                                esp_task_wdt_reset();
                                M5Cardputer.update();
                                if (!M5Cardputer.Keyboard.isChange() || !M5Cardputer.Keyboard.isPressed()) { delay(20); continue; }
                                auto cs = M5Cardputer.Keyboard.keysState();
                                if (cs.del) break;
                                if (cs.enter) { confirmed = true; break; }
                                delay(20);
                            }
                            if (confirmed) {
                                History::clear();
                                UI::drawProcessing("History cleared");
                                delay(800);
                            }
                            UI::drawUtilMenu(items, n, sel); break;
                            }
                }
            }
        }
        delay(20);
    }
}

static String fmtWhen(uint32_t epoch) {
    if (epoch == 0) return "—";
    time_t t = epoch;
    struct tm tm;
    if (!localtime_r(&t, &tm)) return "—";
    char b[24];
    snprintf(b, sizeof b, "%04d-%02d-%02d %02d:%02d",
             tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return String(b);
}

static void doHistory() {
    int total = History::count();
    if (total == 0) {
        UI::drawProcessing("(empty)");
        delay(900);
        return;
    }
    int idx = 0;
    History::Entry e;
    History::get(idx, e);
    int li = findLangIdx(e.lang);
    UI::drawHistoryEntry(e.src, e.dst,
                         li >= 0 ? LANGS[li].name : "?",
                         fmtWhen(e.epoch), idx, total);
    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            if (s.del) return;
            bool moved = false;
            for (char k : s.word) {
                if (k == ';' || k == ',') { idx = (idx - 1 + total) % total; moved = true; }
                else if (k == '.' || k == '/') { idx = (idx + 1) % total; moved = true; }
            }
            if (moved && History::get(idx, e)) {
                int li2 = findLangIdx(e.lang);
                UI::drawHistoryEntry(e.src, e.dst,
                                     li2 >= 0 ? LANGS[li2].name : "?",
                                     fmtWhen(e.epoch), idx, total);
            }
        }
        delay(20);
    }
}

static void doInfo() {
    UI::drawInfo(WifiMgr::isConnected() ? WifiMgr::ip() : String("(offline)"),
                 WifiMgr::isConnected() ? WifiMgr::rssi() : 0,
                 M5Cardputer.Power.getBatteryLevel(),
                 ESP.getFreeHeap(),
                 WiFi.channel());
    while (true) {
        esp_task_wdt_reset();
        M5Cardputer.update();
        if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
            auto s = M5Cardputer.Keyboard.keysState();
            if (s.del || s.enter) return;
        }
        delay(30);
    }
}
