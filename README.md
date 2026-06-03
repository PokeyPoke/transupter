# Transupter

Pocket-sized voice translator for the **M5Stack Cardputer** (ESP32-S3).

Hold the side button → speak → release. Within a few seconds the translation is
shown on screen and spoken back through the speaker.

## Build

```sh
pio run -t upload          # build + flash
pio device monitor         # serial console
```

Requires PlatformIO with the `espressif32` platform. All other deps are pulled
in by `platformio.ini`.

## First boot

1. The device opens a temporary WiFi access point called `Transupter-Setup`.
2. From a phone or laptop, join that network and open `http://192.168.4.1`.
3. Enter your home WiFi credentials and submit.
4. The device reconnects and opens the API key setup portal — paste your
   **Groq**, **Anthropic**, and **OpenAI** keys, submit.
5. The Translator screen appears.

All settings are stored in NVS and persist across reboots.

## Using

- Tap a letter key to select a language pair:
  `c` Czech, `v` Vietnamese, `u` Ukrainian, `r` Russian,
  `m` Mandarin, `j` Japanese, `k` Korean, `e` Universal → English.
- Hold the side button (G0) to record (max 5 s).
- Release to translate. The source and translation appear on screen, and the
  translation is spoken through the speaker.
- Press `Fn` to open Utilities (history, WiFi, keys, info).

## Architecture

| File | Purpose |
|------|---------|
| `src/main.cpp`       | State machine and event loop |
| `src/audio.cpp`      | PDM mic recording, WAV header, I2S playback |
| `src/api.cpp`        | HTTPS clients: Groq Whisper, Anthropic, OpenAI TTS |
| `src/wifi_mgr.cpp`   | WiFi STA connect + AP for setup |
| `src/portal.cpp`     | Captive-portal HTTP forms for WiFi and key entry |
| `src/display_ui.cpp` | All screens, status bar, error popup |
| `src/history.cpp`    | LittleFS ring buffer of last 50 translations |
| `src/settings.cpp`   | NVS persistence for keys and selected language |

## Notes

- WAV recording prefers PSRAM (5 s window); falls back to 2 s in DRAM.
- TLS uses `setInsecure()` for simplicity — replace with a CA bundle if you
  need certificate pinning.
- A 30-second hardware watchdog protects against a hung network call.
- TTS failure is non-fatal: the translation is still displayed.
