#include "weather.h"
#include "config.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

bool Weather::fetch(const String& apiKey, const String& lat, const String& lon,
                    WeatherData& out) {
    if (WiFi.status() != WL_CONNECTED) return false;

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(HTTP_TIMEOUT_MS / 1000);

    HTTPClient http;
    String url = String("https://api.openweathermap.org/data/2.5/weather?lat=")
               + lat + "&lon=" + lon + "&appid=" + apiKey + "&units=metric";

    if (!http.begin(client, url)) return false;
    http.setTimeout(HTTP_TIMEOUT_MS);

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[weather] HTTP %d\n", code);
        http.end();
        return false;
    }

    String body = http.getString();
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, body) != DeserializationError::Ok) {
        Serial.println("[weather] JSON parse failed");
        return false;
    }

    out.temp        = doc["main"]["temp"].as<float>();
    out.humidity    = doc["main"]["humidity"].as<int>();
    out.windSpeed   = doc["wind"]["speed"].as<float>();
    out.condition   = (const char*)(doc["weather"][0]["main"] | "");
    out.description = (const char*)(doc["weather"][0]["description"] | "");
    out.valid       = true;

    Serial.printf("[weather] %.1f°C %s\n", out.temp, out.condition.c_str());
    return true;
}
