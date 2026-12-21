#pragma once
#include <Arduino.h>
#include "config.h"

namespace UI {
    enum Screen {
        SCR_BOOT,
        SCR_IDLE,
        SCR_RECORDING,
        SCR_PROCESSING,
        SCR_RESULT,
        SCR_PORTAL,
        SCR_UTIL_MENU,
        SCR_UTIL_HISTORY,
        SCR_UTIL_INFO,
    };

    void begin();

    // Top status bar (mode | wifi | battery | clock).
    void drawStatusBar(const char* modeName);

    // cursorTile: 0-7 draws a bright outline on that tile (navigation cursor),
    //             -1 = no cursor (cursor same as selected tile).
    void drawIdle(const char* langName, int cursorTile = -1);
    void drawRecording(uint32_t secs, uint32_t samples, const char* label = "???");
    void drawProcessing(const char* step);

    // Like drawProcessing but uses small text — for settings/menu pages with many lines.
    void drawSettingsPage(const char* title, const char* body);
    void drawResult(const String& source, const String& translation,
                    const char* footer = nullptr);
    void drawError(const String& msg);   // popup overlay, returns immediately
    void drawPortal(const String& title, const String& apName,
                    const String& url, const String& hint);

    void drawUtilMenu(const char* items[], int n, int sel);
    void drawHistoryEntry(const String& src, const String& dst,
                          const char* lang, const String& when,
                          int idx, int total);
    void drawInfo(const String& ip, int rssi, int batt, uint32_t heap, int espNowCh);

    // For text-entry on the device keyboard.
    void drawTextEntry(const char* title, const String& value, bool mask);

    // AI Chat result — shows question in dim text, answer below with word wrap.
    void drawChatResponse(const String& question, const String& answer);
}
