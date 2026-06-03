#pragma once
#include <Arduino.h>
#include "config.h"

namespace Settings {
    void begin();

    String getWifiSsid();
    String getWifiPass();
    void   setWifi(const String& ssid, const String& pass);
    bool   hasWifi();

    String getGroqKey();
    String getOpenAIKey();
    void   setGroqKey(const String& k);
    void   setOpenAIKey(const String& k);
    bool   hasAllKeys();

    char   getLangKey();
    void   setLangKey(char k);

    int    getVolume();           // 1..VOLUME_MAX
    void   setVolume(int v);      // clamped to [1, VOLUME_MAX]

    bool   getSilentMode();       // true = skip TTS audio after translation
    void   setSilentMode(bool v);
}
