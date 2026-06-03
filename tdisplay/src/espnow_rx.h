#pragma once
#include <Arduino.h>

#define HUD_MAGIC 0xAC
enum HudMsgType : uint8_t {
    HUD_HELLO       = 0,   // discovery beacon from Cardputer
    HUD_TRANSCRIPT  = 1,
    HUD_TRANSLATION = 2,
};
struct HudPacket { uint8_t magic; uint8_t type; char text[220]; };

namespace EspNowRx {
    void begin();
    bool poll(HudPacket& out);
    void clear();   // discard any pending packet (use when switching channels)
}
