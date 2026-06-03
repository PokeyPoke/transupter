#pragma once
#include <Arduino.h>

namespace WifiMgr {
    void begin(const char* ssid, const char* pass);
    bool isConnected();
    int  rssi();
    void ensureConnected();

    // WiFi scanning
    int  scan(String* outSsids, int maxCount);   // returns count found

    // SoftAP for captive portal
    void startAP(const String& name);
    void stopAP();
}
