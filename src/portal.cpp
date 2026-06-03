#include "portal.h"
#include "settings.h"
#include "wifi_mgr.h"
#include "display_ui.h"
#include "config.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_task_wdt.h>

static const byte DNS_PORT = 53;

static String htmlEsc(const String& s) {
    String o;
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;";  break;
            case '>': o += "&gt;";  break;
            case '"': o += "&quot;"; break;
            default:  o += c;
        }
    }
    return o;
}

static String formUrlDecode(const String& s) {
    String o;
    for (size_t i = 0; i < s.length(); i++) {
        char c = s[i];
        if (c == '+') o += ' ';
        else if (c == '%' && i + 2 < s.length()) {
            char h[3] = {s[i+1], s[i+2], 0};
            o += (char)strtol(h, nullptr, 16);
            i += 2;
        } else o += c;
    }
    return o;
}

static String pageWifi() {
    String html =
        "<!doctype html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Transupter — WiFi</title><style>"
        "body{font-family:system-ui;margin:24px;max-width:480px;background:#111;color:#eee}"
        "h1{font-size:1.2em}label{display:block;margin:12px 0 4px}"
        "input{width:100%;padding:10px;font-size:16px;background:#222;color:#fff;border:1px solid #444;border-radius:6px}"
        "button{margin-top:16px;padding:12px 20px;font-size:16px;background:#0bf;color:#000;border:0;border-radius:6px}"
        "</style></head><body><h1>Transupter — WiFi Setup</h1>"
        "<form method=POST action='/save'>"
        "<label>Network (SSID)</label><input name=ssid required>"
        "<label>Password</label><input name=pass type=password>"
        "<button>Save</button></form></body></html>";
    return html;
}

static String pageKeys() {
    String html =
        "<!doctype html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Transupter — Keys</title><style>"
        "body{font-family:system-ui;margin:24px;max-width:480px;background:#111;color:#eee}"
        "h1{font-size:1.2em}label{display:block;margin:12px 0 4px}"
        "input{width:100%;padding:10px;font-size:14px;background:#222;color:#fff;border:1px solid #444;border-radius:6px}"
        "button{margin-top:16px;padding:12px 20px;font-size:16px;background:#0bf;color:#000;border:0;border-radius:6px}"
        ".note{color:#888;font-size:.9em}"
        "</style></head><body><h1>Transupter — API Keys</h1>"
        "<p class=note>Stored in NVS on the device. Blank = keep existing.</p>"
        "<form method=POST action='/save'>"
        "<label>Groq API key (STT + Translation)</label><input name=groq>"
        "<label>OpenAI API key (TTS)</label><input name=oai>"
        "<button>Save</button></form></body></html>";
    return html;
}

static String pageDone(const String& msg) {
    return "<!doctype html><html><body style='font-family:system-ui;background:#111;color:#eee;padding:24px'>"
           "<h1>Saved</h1><p>" + htmlEsc(msg) + "</p><p>You can close this tab and return to the device.</p>"
           "</body></html>";
}

bool Portal::run(const String& mode, bool (*cancel)()) {
    String ap = "Transupter-Setup";
    WifiMgr::startAP(ap);

    IPAddress apIp = WiFi.softAPIP();
    DNSServer dns;
    dns.start(DNS_PORT, "*", apIp);

    WebServer http(80);
    bool done = false;

    auto serveRoot = [&]() {
        http.send(200, "text/html",
                  mode == "wifi" ? pageWifi() : pageKeys());
    };

    http.on("/", serveRoot);
    http.on("/generate_204", serveRoot);   // Android captive
    http.on("/hotspot-detect.html", serveRoot); // Apple
    http.on("/save", HTTP_POST, [&]() {
        if (mode == "wifi") {
            String s = http.arg("ssid");
            String p = http.arg("pass");
            if (s.length()) Settings::setWifi(s, p);
            http.send(200, "text/html", pageDone("WiFi credentials saved."));
        } else {
            String g = http.arg("groq");
            String o = http.arg("oai");
            if (g.length()) Settings::setGroqKey(g);
            if (o.length()) Settings::setOpenAIKey(o);
            http.send(200, "text/html", pageDone("API keys saved."));
        }
        done = true;
    });
    http.onNotFound(serveRoot);
    http.begin();

    UI::drawPortal(mode == "wifi" ? "WiFi Setup" : "API Keys",
                   ap, String("http://") + apIp.toString(),
                   "ESC on device to cancel");

    uint32_t lastRedraw = 0;
    while (!done) {
        esp_task_wdt_reset();
        dns.processNextRequest();
        http.handleClient();
        delay(2);
        if (cancel && cancel()) { http.stop(); dns.stop(); WifiMgr::stopAP(); return false; }
        if (millis() - lastRedraw > 1500) {
            UI::drawStatusBar(mode == "wifi" ? "WiFi Setup" : "Keys Setup");
            lastRedraw = millis();
        }
    }

    delay(800); // let the browser receive the "Saved" page
    http.stop();
    dns.stop();
    WifiMgr::stopAP();
    return true;
}
