#include "display_ui.h"
#include "config.h"
#include "wifi_mgr.h"
#include <M5Cardputer.h>
#include <time.h>

static auto& d() { return M5Cardputer.Display; }

void UI::begin() {
    d().setRotation(1);
    d().fillScreen(COL_BG);
    d().setTextWrap(false);
    // efontJA_12: ASCII + Latin Extended (Czech ✓) + Cyrillic JIS subset
    // (Russian ✓, Ukrainian ~90% — Ї/І/Є/Ґ render as squares) + Japanese.
    // Mandarin/Korean still need swap-in fonts (efontCN_12 / efontKR_12).
    // lgfxJapanGothic_12 was tried for fuller Cyrillic but it broke Czech,
    // so it's not the right trade.
    d().setFont(&fonts::efontJA_12);
    d().setTextColor(COL_FG, COL_BG);
}

static int battPct() {
    return M5Cardputer.Power.getBatteryLevel();
}

static void clockStr(char* out, size_t n) {
    time_t now = time(nullptr);
    struct tm tm;
    if (now > 1700000000 && localtime_r(&now, &tm)) {
        snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
    } else {
        snprintf(out, n, "--:--");
    }
}

void UI::drawStatusBar(const char* modeName) {
    const int H = 14;
    d().fillRect(0, 0, d().width(), H, COL_STATUS_BG);
    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_STATUS_BG);
    d().setCursor(4, 3);
    d().print(modeName);

    char ck[8]; clockStr(ck, sizeof ck);
    int cw = strlen(ck) * 6;
    d().setCursor(d().width() - cw - 4, 3);
    d().print(ck);

    // Battery
    int bp = battPct();
    char b[8]; snprintf(b, sizeof b, "%d%%", bp);
    int bw = strlen(b) * 6;
    int bx = d().width() - cw - 4 - bw - 8;
    d().setCursor(bx, 3);
    d().setTextColor(bp < 15 ? COL_ERR : COL_FG, COL_STATUS_BG);
    d().print(b);

    // Wifi: green=connected+internet, amber=connected/no internet, red=off
    uint16_t wifiCol = WifiMgr::isConnected()
                       ? (WifiMgr::hasInternet() ? COL_OK : COL_WARN)
                       : COL_ERR;
    int wx = bx - 4 - 6 * 4;
    d().setTextColor(wifiCol, COL_STATUS_BG);
    d().setCursor(wx, 3);
    d().print("WIFI");

    d().setTextColor(COL_FG, COL_BG);
}

// Cards layout: 2×4 language tile grid (left) + info panel (right)
// Tile grid: x=0..151, each tile 74×24px with 2px gaps, 4 rows
// Info panel: x=153..239 (87px wide), vertical divider at x=152
void UI::drawIdle(const char* langName, int cursorTile) {
    // Language tiles — show full English name + key shortcut hint
    struct LangTile { char key; const char* label; const char* full; };
    static const LangTile TILES[] = {
        {'c',"Czech",    "Czech"},    {'v',"Vietnamese","Vietnamese"},
        {'u',"Ukrainian","Ukrainian"},{'r',"Russian",   "Russian"},
        {'m',"Mandarin", "Mandarin"}, {'j',"Japanese",  "Japanese"},
        {'k',"Korean",   "Korean"},   {'f',"Flemish",   "Flemish"},
        {'i',"Italian",  "Italian"},  {'e',"English",   "Universal"},
    };

    d().fillScreen(COL_BG);
    drawStatusBar("Transupter");

    const int TILE_W = 74, TILE_H = 22, GAP = 2;
    const int GRID_X = 0, GRID_Y = 16;
    const int PANEL_X = 153;

    // Vertical divider
    d().drawFastVLine(PANEL_X - 1, GRID_Y, d().height() - GRID_Y, COL_DIM);

    // Tiles: three visual states —
    //   selected (current language): filled COL_ACCENT, black text
    //   cursor  (nav position):      COL_FG bright outline, dim text
    //   normal:                      COL_DIM outline, dim text
    for (int i = 0; i < LANGS_N; i++) {
        int col = i % 2, row = i / 2;
        int tx = GRID_X + col * (TILE_W + GAP);
        int ty = GRID_Y + row * (TILE_H + GAP);
        bool sel = (strcmp(TILES[i].full, langName) == 0 ||
                    strcmp(TILES[i].label, langName) == 0);
        bool cur = (cursorTile == i && !sel);

        d().setTextSize(1);
        uint16_t tileBg  = sel ? COL_ACCENT : COL_BG;
        uint16_t nameCol = sel ? COL_BG : (cur ? COL_FG : COL_DIM);
        uint16_t hintCol = sel ? COL_BG : COL_DIM;
        if (sel)      d().fillRoundRect(tx, ty, TILE_W, TILE_H, 3, COL_ACCENT);
        else          d().fillRoundRect(tx, ty, TILE_W, TILE_H, 3, COL_BG);
        if (cur)      d().drawRoundRect(tx, ty, TILE_W, TILE_H, 3, COL_FG);
        else if (!sel) d().drawRoundRect(tx, ty, TILE_W, TILE_H, 3, COL_DIM);

        // Language name centred in tile
        d().setTextColor(nameCol, tileBg);
        int lw = strlen(TILES[i].label) * 6;
        d().setCursor(tx + (TILE_W - lw) / 2, ty + 4);
        d().print(TILES[i].label);

        // Key shortcut hint (small, bottom of tile)
        d().setTextColor(hintCol, tileBg);
        char hint[2] = { TILES[i].key, 0 };
        d().setCursor(tx + (TILE_W - 6) / 2, ty + 11);
        d().print(hint);
    }

    // Right info panel
    const int PX = PANEL_X + 4;
    d().setTextSize(2);
    d().setTextColor(COL_ACCENT, COL_BG);
    d().setCursor(PX, 20);
    d().print(langName);

    d().setTextSize(1);
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(PX, 60);  d().print("hold=foreign");
    d().setCursor(PX, 72);  d().print("spc =english");
    d().setCursor(PX, 84);  d().print("Fn  =menu");
    d().setCursor(PX, 96);  d().print("p   =replay");
    d().setCursor(PX, 108); d().print(";/. =nav");
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawRecording(uint32_t secs, uint32_t samples, const char* label) {
    d().fillScreen(COL_BG);
    char barTitle[28];
    snprintf(barTitle, sizeof(barTitle), "REC: %s", label ? label : "???");
    drawStatusBar(barTitle);
    d().setTextColor(COL_ERR, COL_BG);
    d().setTextSize(3);
    d().setCursor(8, 28);
    d().printf("[REC] %us", (unsigned)secs);

    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_BG);
    d().setCursor(8, 74);
    d().print("Release to translate");
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(8, 92);
    d().printf("Samples: %u", (unsigned)samples);
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawProcessing(const char* step) {
    d().fillScreen(COL_BG);
    drawStatusBar("Processing");
    d().setTextSize(2);
    d().setCursor(8, 50);
    d().setTextColor(COL_ACCENT, COL_BG);
    d().print(step);
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawSettingsPage(const char* title, const char* body) {
    d().fillScreen(COL_BG);
    drawStatusBar(title);
    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_BG);
    int lh = d().fontHeight() + 3;
    int y  = 20;
    const char* p = body;
    while (*p) {
        const char* nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        char line[80];
        int copy = len < 79 ? len : 79;
        memcpy(line, p, copy);
        line[copy] = '\0';
        d().setCursor(6, y);
        d().print(line);
        y += lh;
        if (!nl) break;
        p = nl + 1;
    }
}

// Word-aware text wrap that respects proportional fonts and UTF-8.
// Splits on ASCII whitespace (safe for UTF-8: continuation bytes are always
// 0x80..0xBF, never 0x20 or 0x0A), then measures candidate lines with
// textWidth() so the wrap point depends on the actual rendered width.
static void wrapPrint(int x, int y, int w, const String& s,
                      int maxLines, uint16_t color) {
    d().setTextColor(color, COL_BG);
    int lh = d().fontHeight() + 1;
    int line = 0;
    int yy = y;

    String curr;
    String word;

    auto flushLine = [&]() {
        if (line >= maxLines) return;
        d().setCursor(x, yy);
        d().print(curr);
        yy += lh;
        line++;
        curr = "";
    };

    auto tryAddWord = [&]() {
        if (word.length() == 0) return;
        String candidate = curr.length() ? curr + " " + word : word;
        if (d().textWidth(candidate) <= w) {
            curr = candidate;
        } else {
            if (curr.length()) flushLine();
            // If the word alone is too wide, just emit it and let it clip.
            curr = word;
        }
        word = "";
    };

    int n = s.length();
    for (int i = 0; i <= n && line < maxLines; i++) {
        char c = (i < n) ? s[i] : 0;
        if (c == 0 || c == ' ' || c == '\n') {
            tryAddWord();
            if (c == '\n' && curr.length()) flushLine();
        } else {
            word += c;
        }
    }
    if (curr.length() && line < maxLines) flushLine();
}

void UI::drawChatResponse(const String& question, const String& answer) {
    d().fillScreen(COL_BG);
    drawStatusBar("AI Chat");
    d().setTextSize(1);
    int W  = d().width() - 12;
    int LH = d().fontHeight() + 1;
    wrapPrint(6, 18, W, question, 2, COL_DIM);
    int ansY = 18 + 2 * LH + 4;
    int ansLines = (d().height() - ansY - 12) / LH;
    wrapPrint(6, ansY, W, answer, ansLines, COL_FG);
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(4, d().height() - 10);
    d().print("BtnA=voice  type=keyboard  DEL=exit");
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawResult(const String& src, const String& dst, const char* footer) {
    d().fillScreen(COL_BG);
    drawStatusBar("Result");
    d().setTextSize(1);
    int W  = d().width() - 12;
    int H  = d().height();
    int LH = d().fontHeight() + 1;

    if (footer && footer[0] != '\0') {
        // Audio diagnostic mode — devote most of the screen to the
        // diagnostic so long error messages are fully visible. Translation
        // stays at the top in 2 lines; everything else is the diagnostic.
        int trH = 2 * LH;
        wrapPrint(6, 18, W, dst, 2, COL_OK);
        int diagY = 18 + trH + 4;
        int diagLines = (H - diagY - 2) / LH;
        wrapPrint(6, diagY, W, String(footer), diagLines, COL_WARN);
    } else {
        // Normal result screen: source on top, translation below.
        int contentTop  = 18;
        int contentH    = H - contentTop - 2;
        int srcLinesMax = max(2, (contentH * 4 / 10) / LH);
        int dstLinesMax = max(2, (contentH * 6 / 10) / LH);
        wrapPrint(6, contentTop, W, src, srcLinesMax, COL_DIM);
        int dstY = contentTop + srcLinesMax * LH + 2;
        wrapPrint(6, dstY, W, dst, dstLinesMax, COL_OK);
    }
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawError(const String& msg) {
    int W = d().width(), H = d().height();
    int pw = W - 16, ph = 50;
    int px = 8, py = (H - ph) / 2;
    d().fillRect(px, py, pw, ph, COL_ERR);
    d().drawRect(px, py, pw, ph, COL_FG);
    d().setTextColor(COL_FG, COL_ERR);
    d().setTextSize(1);
    d().setCursor(px + 6, py + 6);
    d().print("Error");
    wrapPrint(px + 6, py + 22, pw - 12, msg, 3, COL_FG);
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawPortal(const String& title, const String& apName,
                    const String& url, const String& hint) {
    d().fillScreen(COL_BG);
    drawStatusBar("Setup");
    d().setTextSize(2);
    d().setCursor(6, 18);
    d().setTextColor(COL_ACCENT, COL_BG);
    d().print(title);

    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_BG);
    d().setCursor(6, 46);
    d().print("Join WiFi:");
    d().setCursor(6, 58);
    d().setTextColor(COL_OK, COL_BG);
    d().print(apName);
    d().setTextColor(COL_FG, COL_BG);
    d().setCursor(6, 76);
    d().print("Open in browser:");
    d().setCursor(6, 88);
    d().setTextColor(COL_OK, COL_BG);
    d().print(url);
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(6, 108);
    d().print(hint);
    d().setTextColor(COL_FG, COL_BG);
}

// 2-column tile grid menu. Tiles sized to fit up to 8 items in 135px height.
// Tile: 113px wide × 25px tall, 2px gaps, 6px left/right margin, starts y=15.
// Navigation: .=next  ;=prev  Enter=select  Del=back
void UI::drawUtilMenu(const char* items[], int n, int sel) {
    d().fillScreen(COL_BG);
    drawStatusBar("Menu");

    const int COLS  = 2;
    const int TW    = 113, TH = 25, GAP = 2, MX = 6, MY = 15;
    d().setTextSize(1);

    for (int i = 0; i < n; i++) {
        int col = i % COLS, row = i / COLS;
        int tx = MX + col * (TW + GAP);
        int ty = MY + row * (TH + GAP);
        bool isSel = (i == sel);
        uint16_t bg = isSel ? COL_ACCENT : COL_STATUS_BG;
        uint16_t fg = isSel ? COL_BG : COL_FG;
        d().fillRoundRect(tx, ty, TW, TH, 4, bg);
        if (!isSel) d().drawRoundRect(tx, ty, TW, TH, 4, COL_DIM);
        d().setTextColor(fg, bg);
        // Centre label vertically and horizontally
        int tw = d().textWidth(items[i]);
        d().setCursor(tx + (TW - tw) / 2, ty + (TH - d().fontHeight()) / 2);
        d().print(items[i]);
    }

    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawHistoryEntry(const String& src, const String& dst,
                          const char* lang, const String& when,
                          int idx, int total) {
    d().fillScreen(COL_BG);
    drawStatusBar("History");
    d().setTextSize(1);
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(6, 18);
    d().printf("%d/%d  %s  %s", idx + 1, total, lang, when.c_str());
    wrapPrint(6, 32, d().width() - 12, src, 4, COL_FG);
    wrapPrint(6, 76, d().width() - 12, dst, 5, COL_OK);
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(4, d().height() - 10);
    d().print(";/.=prev/next  ESC=back");
    d().setTextColor(COL_FG, COL_BG);
}

void UI::drawInfo(const String& ip, int rssi, int batt, uint32_t heap, int espNowCh) {
    d().fillScreen(COL_BG);
    drawStatusBar("Info");
    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_BG);
    int y = 20;
    d().setCursor(6, y); d().printf("FW:   %s", FW_VERSION);            y += 12;
    d().setCursor(6, y); d().printf("IP:   %s", ip.c_str());            y += 12;
    d().setCursor(6, y); d().printf("RSSI: %d dBm", rssi);              y += 12;
    d().setCursor(6, y); d().printf("Batt: %d %%", batt);               y += 12;
    d().setCursor(6, y); d().printf("Heap: %u", (unsigned)heap);        y += 12;
    d().setCursor(6, y); d().printf("PSRAM:%s", psramFound() ? "yes" : "no"); y += 12;
    d().setCursor(6, y); d().printf("Ch:   %d", espNowCh);              y += 12;
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(4, d().height() - 10);
    d().print("ESC=back");
}

void UI::drawTextEntry(const char* title, const String& value, bool mask) {
    d().fillScreen(COL_BG);
    drawStatusBar(title);
    d().setTextSize(1);
    d().setTextColor(COL_FG, COL_BG);
    d().setCursor(6, 28);
    d().print(title);
    d().drawRect(6, 50, d().width() - 12, 24, COL_DIM);
    d().setCursor(10, 58);
    if (mask) {
        for (int i = 0; i < (int)value.length(); i++) d().print('*');
    } else {
        // show only the tail if too long
        int maxc = (d().width() - 24) / 6;
        if ((int)value.length() > maxc) d().print(value.substring(value.length() - maxc));
        else d().print(value);
    }
    d().setTextColor(COL_DIM, COL_BG);
    d().setCursor(6, 90);
    d().print("Type. ENTER=ok  ESC=cancel");
    d().setCursor(6, 102);
    d().print("DEL=backspace");
    d().setTextColor(COL_FG, COL_BG);
}
