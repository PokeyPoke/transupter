#pragma once
#include <Arduino.h>

namespace DisplayUI {
    void begin();
    void drawStatusBar(bool linked);  // green dot = Cardputer seen in last 30s
    void drawTranslation(const String& text);
    void drawTranscript(const String& text);
    void drawReady();
    void drawSearching(int ch);       // "Scanning ch N..." during channel discovery

    // Backlight control — display sleeps when idle, wakes on translation.
    void wakeDisplay();
    void sleepDisplay();
}
