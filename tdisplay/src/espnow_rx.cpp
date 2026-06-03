#include "espnow_rx.h"
#include <esp_now.h>
#include <WiFi.h>
#include <freertos/portmacro.h>
#include <string.h>

static portMUX_TYPE  s_mux    = portMUX_INITIALIZER_UNLOCKED;
static HudPacket     s_buf;
static bool          s_hasNew = false;

static void onRecv(const uint8_t* /*mac*/, const uint8_t* data, int len) {
    if (len != (int)sizeof(HudPacket)) return;
    const HudPacket* p = (const HudPacket*)data;
    if (p->magic != HUD_MAGIC) return;
    if (p->type > HUD_TRANSLATION) return;
    portENTER_CRITICAL(&s_mux);
    memcpy(&s_buf, p, sizeof(HudPacket));
    s_hasNew = true;
    portEXIT_CRITICAL(&s_mux);
}

void EspNowRx::begin() {
    if (esp_now_init() != ESP_OK) {
        Serial.println("[espnow] init failed");
        return;
    }
    esp_now_register_recv_cb(onRecv);
    Serial.println("[espnow] receiver ready");
}

bool EspNowRx::poll(HudPacket& out) {
    bool got = false;
    portENTER_CRITICAL(&s_mux);
    if (s_hasNew) {
        out      = s_buf;
        s_hasNew = false;
        got      = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return got;
}

void EspNowRx::clear() {
    portENTER_CRITICAL(&s_mux);
    s_hasNew = false;
    portEXIT_CRITICAL(&s_mux);
}
