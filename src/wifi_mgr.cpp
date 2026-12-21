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
    int count = Settings::getSavedNetworkCount();
    if (count == 0) return false;

    String bestSsid, bestPass;

    if (count == 1) {
        // Single network: connect directly, no scan overhead.
        auto c = Settings::getSavedNetwork(0);
        bestSsid = c.ssid;
        bestPass = c.pass;
    } else {
        // Multiple networks: scan and pick the strongest visible one.
        WiFi.mode(WIFI_STA);
        int n = WiFi.scanNetworks();
        int bestRssi = -200;
        for (int i = 0; i < n; i++) {
            String scannedSsid = WiFi.SSID(i);
            int scannedRssi    = WiFi.RSSI(i);
            for (int j = 0; j < count; j++) {
                auto c = Settings::getSavedNetwork(j);
                if (c.ssid == scannedSsid && scannedRssi > bestRssi) {
                    bestRssi = scannedRssi;
                    bestSsid = c.ssid;
                    bestPass = c.pass;
                }
            }
        }
        WiFi.scanDelete();
        // Fallback: no saved network visible — try first saved entry.
        if (bestSsid.isEmpty()) {
            auto c = Settings::getSavedNetwork(0);
            bestSsid = c.ssid;
            bestPass = c.pass;
        }
    }

    WiFi.mode(WIFI_STA);
    WiFi.begin(bestSsid.c_str(), bestPass.c_str());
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
