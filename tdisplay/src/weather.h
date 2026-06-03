#pragma once
#include <Arduino.h>

struct WeatherData {
    float   temp        = 0;
    int     humidity    = 0;
    float   windSpeed   = 0;
    String  condition;    // "Clear", "Clouds", "Rain" …
    String  description;  // "light rain" …
    bool    valid       = false;
};

namespace Weather {
    bool fetch(const String& apiKey, const String& lat, const String& lon,
               WeatherData& out);
}
