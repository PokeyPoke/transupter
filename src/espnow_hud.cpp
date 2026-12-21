#include "espnow_hud.h"
#include <WiFi.h>
#include <esp_now.h>
#include <string.h>

#define HUD_MAGIC    0xAC
#define HUD_MAX_TEXT 219

enum HudMsgType : uint8_t { HUD_TRANSCRIPT = 1, HUD_TRANSLATION = 2, HUD_FOREIGN = 3 };

struct HudPacket {
    uint8_t magic;
    uint8_t type;
    char    text[HUD_MAX_TEXT + 1];
};

static const uint8_t BROADCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
static bool s_ready = false;

// Broadcast has no ACK — send each packet 3 times with short gaps to
// statistically survive a single burst of RF interference.
static void sendRaw(const HudPacket& pkt) {
    for (int i = 0; i < 3; i++) {
        esp_now_send(BROADCAST, (uint8_t*)&pkt, sizeof(pkt));
        if (i < 2) delay(8);
    }
}

void EspNowHud::begin() {
    if (esp_now_init() != ESP_OK) {
        Serial.println("[espnow_hud] init failed");
        return;
    }
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, BROADCAST, 6);
    peer.channel = 0;  // 0 = use current WiFi channel; avoids stale channel after reconnect
    peer.encrypt = false;
    esp_now_add_peer(&peer);
    s_ready = true;
    Serial.printf("[espnow_hud] ready on channel %d\n", WiFi.channel());
}

void EspNowHud::stop() {
    if (!s_ready) return;
    esp_now_deinit();
    s_ready = false;
}

static void sendPacket(HudMsgType type, const String& text) {
    if (!s_ready) return;
    HudPacket pkt = {};
    pkt.magic = HUD_MAGIC;
    pkt.type  = (uint8_t)type;
    strncpy(pkt.text, text.c_str(), HUD_MAX_TEXT);
    sendRaw(pkt);
}

void EspNowHud::sendHello() {
    if (!s_ready) return;
    HudPacket pkt = {};
    pkt.magic = HUD_MAGIC;
    pkt.type  = 0;  // HUD_HELLO
    // Encode our WiFi channel so the T-Display can switch to it directly
    // instead of brute-force scanning all channels.
    snprintf(pkt.text, sizeof(pkt.text), "ch=%d", WiFi.channel());
    sendRaw(pkt);
}

void EspNowHud::send(const String& transcript, const String& translation) {
    sendPacket(HUD_TRANSCRIPT, transcript);
    delay(15);  // give receivers time to poll transcript before translation arrives (poll rate = 10 ms)
    sendPacket(HUD_TRANSLATION, translation);
}

void EspNowHud::sendForeign(const String& text) {
    sendPacket(HUD_FOREIGN, text);
}

