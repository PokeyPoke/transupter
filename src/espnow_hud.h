#pragma once
#include <Arduino.h>

namespace EspNowHud {
    // Call once after WiFi connects. Registers broadcast peer.
    void begin();

    // Periodic discovery beacon — call from loop() every ~1s so the
    // T-Display can find the correct channel automatically.
    void sendHello();

    // Broadcast transcript + translation to any listening HUD device.
    void send(const String& transcript, const String& translation);
}
