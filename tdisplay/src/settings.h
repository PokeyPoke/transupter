#pragma once
#include <Arduino.h>

namespace Settings {
    void begin();

    // WiFi
    bool   hasWifi();
    String getWifiSsid();
    String getWifiPass();
    void   setWifi(const String& ssid, const String& pass);

    // OpenWeatherMap
    bool   hasOwm();
    String getOwmKey();
    String getOwmLat();
    String getOwmLon();
    void   setOwm(const String& key, const String& lat, const String& lon);

    // Groq (Phase 4B)
    bool   hasGroqKey();
    String getGroqKey();
    void   setGroqKey(const String& k);
}
