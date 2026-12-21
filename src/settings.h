#pragma once
#include <Arduino.h>
#include "config.h"

namespace Settings {
    void begin();

    // Legacy single-network API (still works, delegates to multi-network storage).
    String getWifiSsid();
    String getWifiPass();
    void   setWifi(const String& ssid, const String& pass);
    bool   hasWifi();

    // Multi-network API (up to 5 saved networks).
    struct WifiCred { String ssid; String pass; };
    int      getSavedNetworkCount();
    WifiCred getSavedNetwork(int idx);
    void     addSavedNetwork(const String& ssid, const String& pass);
    void     clearSavedNetworks();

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

    bool   getForeignTtsOnly();   // true = TTS only when output is foreign language
    void   setForeignTtsOnly(bool v);

    bool   getLocalTts();         // true = use on-device SAM TTS instead of cloud
    void   setLocalTts(bool v);
}
