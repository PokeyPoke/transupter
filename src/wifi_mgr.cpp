#include "wifi_mgr.h"
#include "settings.h"
#include <WiFi.h>

static bool s_hasInternet = false;

void WifiMgr::begin() {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);
}

bool WifiMgr::connect(uint32_t timeoutMs) {
    if (!Settings::hasWifi()) return false;
    String s = Settings::getWifiSsid();
    String p = Settings::getWifiPass();
    WiFi.mode(WIFI_STA);
    WiFi.begin(s.c_str(), p.c_str());
    uint32_t t0 = millis();
    while (millis() - t0 < timeoutMs) {
        if (WiFi.status() == WL_CONNECTED) return true;
        delay(100);
    }
    return false;
}

bool   WifiMgr::isConnected() { return WiFi.status() == WL_CONNECTED; }
int    WifiMgr::rssi()        { return WiFi.RSSI(); }
String WifiMgr::ip()          { return WiFi.localIP().toString(); }
String WifiMgr::ssid()        { return WiFi.SSID(); }

void WifiMgr::startAP(const String& apName) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(apName.c_str());
    delay(100);
}

void WifiMgr::stopAP() {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
}

void WifiMgr::setInternetOk(bool ok) { s_hasInternet = ok; }
bool WifiMgr::hasInternet()          { return s_hasInternet; }
