#pragma once
#include <Arduino.h>

namespace LocalTts {
    // langCode: ISO 639-1 code ("en", "cs", "vi", "uk", "ru", "zh", "ja", "ko")
    bool speak(const String& text, const String& langCode = "en");
}
