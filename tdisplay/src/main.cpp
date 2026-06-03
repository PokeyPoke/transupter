#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include "config.h"
#include "display_ui.h"
#include "espnow_rx.h"

static const int CHANNELS[] = {1, 6, 11, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13};
static const int N_CH = sizeof(CHANNELS) / sizeof(CHANNELS[0]);

static uint32_t s_lastPacket         = 0;
static uint32_t s_lastTranslation    = 0;
static int      s_ch                 = 0;
static int      s_savedCh            = 0;  // cached NVS value — avoids per-second NVS reads
static const uint32_t HELLO_TIMEOUT     = 90000;  // translations can block loop for ~30s
static const uint32_t DISPLAY_SLEEP_MS  = 30000;
static const uint32_t READY_SLEEP_MS    = 10000;

static Preferences prefs;

// Try hintCh first (fast path ~1.5s), then fall back to full scan (~23s worst case).
static int autoDiscoverChannel(int hintCh = 0) {
    if (hintCh > 0) {
        esp_wifi_set_channel(hintCh, WIFI_SECOND_CHAN_NONE);
        EspNowRx::clear();
        DisplayUI::drawSearching(hintCh);
        uint32_t t0 = millis();
        while (millis() - t0 < 1500) {
            HudPacket pkt;
            if (EspNowRx::poll(pkt)) {
                Serial.printf("[hud] Cardputer on saved ch %d\n", hintCh);
                return hintCh;
            }
            delay(10);
        }
        Serial.printf("[hud] saved ch %d no response, full scan\n", hintCh);
    }

    for (int pass = 0; pass < 3; pass++) {
        for (int ci = 0; ci < N_CH; ci++) {
            int ch = CHANNELS[ci];
            esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
            EspNowRx::clear();
            DisplayUI::drawSearching(ch);
            uint32_t t0 = millis();
            while (millis() - t0 < 600) {
                HudPacket pkt;
                if (EspNowRx::poll(pkt)) {
                    Serial.printf("[hud] Cardputer on ch %d\n", ch);
                    return ch;
                }
                delay(10);
            }
        }
    }
    Serial.println("[hud] not found, using ch 1");
    return 1;
}

static void saveChannel(int ch) {
    if (ch != s_savedCh) {
        s_savedCh = ch;
        prefs.putInt("ch", ch);
        Serial.printf("[hud] saved channel %d to NVS\n", ch);
    }
}

void setup() {
    Serial.begin(115200);
    DisplayUI::begin();
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    EspNowRx::begin();

    prefs.begin("transupter", false);
    s_savedCh = prefs.getInt("ch", 0);
    Serial.printf("[hud] NVS saved channel: %d\n", s_savedCh);

    s_ch = autoDiscoverChannel(s_savedCh);
    saveChannel(s_ch);
    esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE);
    DisplayUI::drawReady();
    DisplayUI::drawStatusBar(false);
    s_lastTranslation = millis() - DISPLAY_SLEEP_MS + READY_SLEEP_MS;
}

void loop() {
    // Re-scan if Cardputer silent for HELLO_TIMEOUT
    if (s_lastPacket > 0 && millis() - s_lastPacket > HELLO_TIMEOUT) {
        s_lastPacket = 0;
        DisplayUI::wakeDisplay();
        s_ch = autoDiscoverChannel(s_savedCh);
        saveChannel(s_ch);
        esp_wifi_set_channel(s_ch, WIFI_SECOND_CHAN_NONE);
        DisplayUI::drawReady();
        s_lastTranslation = millis() - DISPLAY_SLEEP_MS + READY_SLEEP_MS;
    }

    // Sleep display 30s after last translation
    if (s_lastTranslation > 0 && millis() - s_lastTranslation > DISPLAY_SLEEP_MS) {
        s_lastTranslation = 0;
        DisplayUI::sleepDisplay();
    }

    // Update link dot every second
    static uint32_t lastStatusTick = 0;
    if (millis() - lastStatusTick >= 1000) {
        lastStatusTick = millis();
        DisplayUI::drawStatusBar(s_lastPacket > 0 && millis() - s_lastPacket < 30000);
    }

    HudPacket pkt;
    if (EspNowRx::poll(pkt)) {
        s_lastPacket = millis();

        if (pkt.type == HUD_HELLO) {
            // Parse the channel the Cardputer is on and keep NVS current.
            int ch = 0;
            if (sscanf(pkt.text, "ch=%d", &ch) == 1 && ch > 0) {
                saveChannel(ch);
            }
        } else if (pkt.type == HUD_TRANSLATION) {
            DisplayUI::wakeDisplay();
            s_lastTranslation = millis();
            DisplayUI::drawStatusBar(true);
            DisplayUI::drawTranslation(pkt.text);
        } else if (pkt.type == HUD_TRANSCRIPT) {
            DisplayUI::wakeDisplay();
            s_lastTranslation = millis();
            DisplayUI::drawStatusBar(true);
            DisplayUI::drawTranscript(pkt.text);
        }
    }

    delay(50);
}
