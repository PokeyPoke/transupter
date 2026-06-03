#pragma once
#include <Arduino.h>

namespace WifiMgr {
    void begin();
    bool connect(uint32_t timeoutMs = 12000);
    bool isConnected();
    int  rssi();
    String ip();
    String ssid();

    // Internet reachability. Passively updated by setInternetOk() when API
    // calls succeed or fail with a connection error. hasInternet() is cheap.
    void setInternetOk(bool ok);
    bool hasInternet();

    // AP for setup portal
    void startAP(const String& apName);
    void stopAP();
}
