#pragma once
#include <Arduino.h>

namespace EspNowHud {
    // Call once after WiFi connects. Registers broadcast peer.
    void begin();

    // Deinit ESP-NOW so WiFi radio is free for scanning.
    void stop();

    // Periodic discovery beacon — call from loop() every ~1s so the
    // T-Display can find the correct channel automatically.
    void sendHello();

    // Broadcast transcript + translation to any listening HUD device.
    void send(const String& transcript, const String& translation);

    // Broadcast foreign-language output (HUD_FOREIGN type 3) for receivers
    // that display only foreign-language text (e.g. c3display 1.3" OLED).
    // Call this after send() only when the translation result is foreign (toEnglish=false).
    void sendForeign(const String& foreignText);
}
