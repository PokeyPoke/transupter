#pragma once
#include <Arduino.h>

// ===== Hardware (T-Display ESP32) =====
#define PIN_TFT_BL     4    // backlight (PWM)
#define PIN_BTN_LEFT   0    // boot/left button
#define PIN_BTN_RIGHT 35    // right button

// ===== Display layout (landscape 240x135, setRotation(1)) =====
#define DISP_W       240
#define DISP_H       135

// Status bar — full width, top
#define STATUS_Y       0
#define STATUS_H      18

// Two-column panel row (middle) — 1px gap above
#define PANEL_Y       19
#define PANEL_H       56

// Left column: notifications  (x 0..119)
#define NOTIF_X        0
#define NOTIF_Y       PANEL_Y
#define NOTIF_W      119
#define NOTIF_H      PANEL_H

// Right column: weather  (x 120..239)
#define WEATHER_X    120
#define WEATHER_Y    PANEL_Y
#define WEATHER_W    120
#define WEATHER_H    PANEL_H

// Bottom: translation  (x 0..239, 1px gap above)
#define TRANS_X        0
#define TRANS_Y       76    // PANEL_Y + PANEL_H + 1
#define TRANS_W       DISP_W
#define TRANS_H       59    // DISP_H - TRANS_Y

// ===== Colors (RGB565) =====
#define COL_BG        0x0000   // black
#define COL_FG        0xFFFF   // white
#define COL_DIM       0x7BEF   // mid-grey
#define COL_ACCENT    0x07FF   // cyan
#define COL_OK        0x07E0   // green
#define COL_WARN      0xFD20   // amber
#define COL_ERR       0xF800   // red
#define COL_DIVIDER   0x2104   // dark grey divider
#define COL_HDR_BG    0x18C3   // panel header background

// ===== Network =====
#define HTTP_TIMEOUT_MS      15000
#define WEATHER_INTERVAL_MS  (10UL * 60UL * 1000UL)   // 10 minutes

// No WiFi config needed — T-Display auto-discovers the channel by listening
// for the Cardputer's ESP-NOW hello beacon across all channels.
