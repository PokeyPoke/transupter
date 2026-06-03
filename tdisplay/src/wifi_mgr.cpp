#include "wifi_mgr.h"
#include <WiFi.h>

static const char* s_ssid = nullptr;
static const char* s_pass = nullptr;

void WifiMgr::begin(const char* ssid, const char* pass) {
    s_ssid = ssid;
    s_pass = pass;
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, pass);
    Serial.printf("[wifi] connecting to %s\n", ssid);
}

bool WifiMgr::isConnected() {
    return WiFi.status() == WL_CONNECTED;
}

int WifiMgr::rssi() {
    return WiFi.RSSI();
}

void WifiMgr::ensureConnected() {
    if (WiFi.status() == WL_CONNECTED) return;
    Serial.println("[wifi] reconnecting");
    WiFi.disconnect();
    WiFi.begin(s_ssid, s_pass);
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 10000) delay(200);
}

int WifiMgr::scan(String* out, int maxCount) {
    WiFi.mode(WIFI_STA);
    int n = WiFi.scanNetworks();
    if (n < 0) n = 0;
    int count = min(n, maxCount);
    for (int i = 0; i < count; i++) out[i] = WiFi.SSID(i);
    WiFi.scanDelete();
    return count;
}

void WifiMgr::startAP(const String& name) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(name.c_str());
    Serial.printf("[wifi] AP started: %s\n", name.c_str());
}

void WifiMgr::stopAP() {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    Serial.println("[wifi] AP stopped");
}
