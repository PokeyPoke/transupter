#include "history.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <time.h>

static const char* PATH = "/history.jsonl";
static const int MAX_ENTRIES = 50;

void History::begin() {
    if (!LittleFS.begin(true)) {
        // formatted on failure
    }
}

static void readAll(std::vector<String>& lines) {
    if (!LittleFS.exists(PATH)) return;
    File f = LittleFS.open(PATH, "r");
    if (!f) return;
    while (f.available()) {
        String l = f.readStringUntil('\n');
        l.trim();
        if (l.length()) lines.push_back(l);
    }
    f.close();
}

static void writeAll(const std::vector<String>& lines) {
    File f = LittleFS.open(PATH, "w");
    if (!f) return;
    for (auto& l : lines) { f.print(l); f.print('\n'); }
    f.close();
}

void History::append(char lang, const String& src, const String& dst) {
    JsonDocument doc;
    doc["k"] = String(lang);
    doc["t"] = (uint32_t)time(nullptr);
    doc["s"] = src;
    doc["d"] = dst;
    String line;
    serializeJson(doc, line);

    std::vector<String> lines;
    readAll(lines);
    lines.push_back(line);
    while ((int)lines.size() > MAX_ENTRIES) lines.erase(lines.begin());
    writeAll(lines);
}

int History::count() {
    std::vector<String> lines;
    readAll(lines);
    return lines.size();
}

bool History::get(int idx, Entry& out) {
    std::vector<String> lines;
    readAll(lines);
    int n = lines.size();
    if (idx < 0 || idx >= n) return false;
    // newest first → reverse index
    String line = lines[n - 1 - idx];
    JsonDocument doc;
    if (deserializeJson(doc, line)) return false;
    const char* k = doc["k"] | "?";
    out.lang  = k[0];
    out.epoch = doc["t"] | 0;
    out.src   = (const char*)(doc["s"] | "");
    out.dst   = (const char*)(doc["d"] | "");
    return true;
}

void History::clear() {
    if (LittleFS.exists(PATH)) LittleFS.remove(PATH);
}
