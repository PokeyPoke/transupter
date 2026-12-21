#include "settings.h"
#include "config.h"
#include <Preferences.h>

static Preferences prefs;

void Settings::begin() {
    prefs.begin("transupter", false);

    // One-time migration: if old single-network keys exist and multi-network
    // list is empty, import the old credential as the first saved network.
    if (!prefs.isKey("nwcnt") || prefs.getInt("nwcnt", 0) == 0) {
        String oldSsid = prefs.getString("ssid", "");
        if (oldSsid.length() > 0) {
            prefs.putString("s0", oldSsid);
            prefs.putString("p0", prefs.getString("pass", ""));
            prefs.putInt("nwcnt", 1);
        }
    }
}

// ---- Multi-network storage ----

int Settings::getSavedNetworkCount() {
    return prefs.getInt("nwcnt", 0);
}

Settings::WifiCred Settings::getSavedNetwork(int idx) {
    if (idx < 0 || idx >= getSavedNetworkCount()) return {"", ""};
    char ks[4], kp[4];
    snprintf(ks, sizeof ks, "s%d", idx);
    snprintf(kp, sizeof kp, "p%d", idx);
    return { prefs.getString(ks, ""), prefs.getString(kp, "") };
}

void Settings::addSavedNetwork(const String& ssid, const String& pass) {
    int count = getSavedNetworkCount();

    // Update in-place if SSID already saved.
    for (int i = 0; i < count; i++) {
        char ks[4]; snprintf(ks, sizeof ks, "s%d", i);
        if (prefs.getString(ks, "") == ssid) {
            char kp[4]; snprintf(kp, sizeof kp, "p%d", i);
            prefs.putString(kp, pass);
            return;
        }
    }

    // Evict oldest (index 0) if at capacity.
    if (count >= 5) {
        for (int i = 0; i < 4; i++) {
            char ks0[4], ks1[4], kp0[4], kp1[4];
            snprintf(ks0, sizeof ks0, "s%d", i);
            snprintf(ks1, sizeof ks1, "s%d", i + 1);
            snprintf(kp0, sizeof kp0, "p%d", i);
            snprintf(kp1, sizeof kp1, "p%d", i + 1);
            prefs.putString(ks0, prefs.getString(ks1, ""));
            prefs.putString(kp0, prefs.getString(kp1, ""));
        }
        count = 4;
    }

    char ks[4], kp[4];
    snprintf(ks, sizeof ks, "s%d", count);
    snprintf(kp, sizeof kp, "p%d", count);
    prefs.putString(ks, ssid);
    prefs.putString(kp, pass);
    prefs.putInt("nwcnt", count + 1);
}

void Settings::clearSavedNetworks() {
    int count = getSavedNetworkCount();
    for (int i = 0; i < count; i++) {
        char ks[4], kp[4];
        snprintf(ks, sizeof ks, "s%d", i);
        snprintf(kp, sizeof kp, "p%d", i);
        prefs.remove(ks);
        prefs.remove(kp);
    }
    prefs.putInt("nwcnt", 0);
}

// ---- Legacy single-network API (delegates to multi-network storage) ----

String Settings::getWifiSsid() {
    return getSavedNetworkCount() > 0 ? getSavedNetwork(0).ssid : "";
}
String Settings::getWifiPass() {
    return getSavedNetworkCount() > 0 ? getSavedNetwork(0).pass : "";
}
void Settings::setWifi(const String& s, const String& p) {
    addSavedNetwork(s, p);
}
bool Settings::hasWifi() { return getSavedNetworkCount() > 0; }

String Settings::getGroqKey()   { return prefs.getString("kgroq", ""); }
String Settings::getOpenAIKey() { return prefs.getString("koai",  ""); }
void Settings::setGroqKey(const String& k)   { prefs.putString("kgroq", k); }
void Settings::setOpenAIKey(const String& k) { prefs.putString("koai",  k); }

bool Settings::hasAllKeys() {
    // Groq handles both STT (Whisper) and translation (Llama 3.3 70B);
    // OpenAI handles TTS. Anthropic key is no longer required.
    return getGroqKey().length() > 0
        && getOpenAIKey().length() > 0;
}

char Settings::getLangKey() {
    String s = prefs.getString("lang", "c");
    return s.length() ? s[0] : 'c';
}
void Settings::setLangKey(char k) {
    char b[2] = {k, 0};
    prefs.putString("lang", b);
}

int Settings::getVolume() {
    int v = prefs.getInt("vol", VOLUME_DEFAULT);
    if (v < VOLUME_MIN) v = VOLUME_MIN;
    if (v > VOLUME_MAX) v = VOLUME_MAX;
    return v;
}
void Settings::setVolume(int v) {
    if (v < VOLUME_MIN) v = VOLUME_MIN;
    if (v > VOLUME_MAX) v = VOLUME_MAX;
    prefs.putInt("vol", v);
}

bool Settings::getSilentMode() { return prefs.getBool("silent", false); }
void Settings::setSilentMode(bool v) { prefs.putBool("silent", v); }

bool Settings::getForeignTtsOnly() { return prefs.getBool("fto", false); }
void Settings::setForeignTtsOnly(bool v) { prefs.putBool("fto", v); }

bool Settings::getLocalTts() { return prefs.getBool("ltts", false); }
void Settings::setLocalTts(bool v) { prefs.putBool("ltts", v); }
