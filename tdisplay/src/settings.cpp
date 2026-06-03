#include "settings.h"
#include <Preferences.h>

// Auto-import compile-time defaults from secrets.h on first boot
#if __has_include("secrets.h")
#include "secrets.h"
#endif

static Preferences prefs;

void Settings::begin() {
    prefs.begin("hud", false);

#if defined(WIFI_SSID)
    if (!hasWifi()) setWifi(WIFI_SSID, WIFI_PASS);
#endif
#if defined(OWM_API_KEY)
    if (!hasOwm()) setOwm(OWM_API_KEY, OWM_LAT, OWM_LON);
#endif
}

bool   Settings::hasWifi()         { return prefs.isKey("ssid"); }
String Settings::getWifiSsid()     { return prefs.getString("ssid", ""); }
String Settings::getWifiPass()     { return prefs.getString("pass", ""); }
void   Settings::setWifi(const String& s, const String& p) {
    prefs.putString("ssid", s);
    prefs.putString("pass", p);
}

bool   Settings::hasOwm()          { return prefs.isKey("owmkey"); }
String Settings::getOwmKey()       { return prefs.getString("owmkey", ""); }
String Settings::getOwmLat()       { return prefs.getString("owmlat", "0"); }
String Settings::getOwmLon()       { return prefs.getString("owmlon", "0"); }
void   Settings::setOwm(const String& k, const String& lat, const String& lon) {
    prefs.putString("owmkey", k);
    prefs.putString("owmlat", lat);
    prefs.putString("owmlon", lon);
}

bool   Settings::hasGroqKey()      { return prefs.isKey("groq"); }
String Settings::getGroqKey()      { return prefs.getString("groq", ""); }
void   Settings::setGroqKey(const String& k) { prefs.putString("groq", k); }
