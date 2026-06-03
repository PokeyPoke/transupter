#include "settings.h"
#include "config.h"
#include <Preferences.h>

static Preferences prefs;

void Settings::begin() {
    prefs.begin("transupter", false);
}

String Settings::getWifiSsid() { return prefs.getString("ssid", ""); }
String Settings::getWifiPass() { return prefs.getString("pass", ""); }
void Settings::setWifi(const String& s, const String& p) {
    prefs.putString("ssid", s);
    prefs.putString("pass", p);
}
bool Settings::hasWifi() { return getWifiSsid().length() > 0; }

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
