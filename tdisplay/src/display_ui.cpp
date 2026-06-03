#include "display_ui.h"
#include "config.h"
#include <TFT_eSPI.h>
#include "fonts/font_latin28.h"
#include "fonts/font_latin20.h"
#include "fonts/font_latin14.h"
#include "fonts/font_latin10.h"

static bool    s_displayOn  = true;
static int8_t  s_statusLast = -1;

// Layout (landscape 240×135):
//   Status dot:  y=0,  h=10 (linked/unlinked indicator only)
//   Translation: y=11, h=100 (large, vertically centered)
//   Transcript:  y=112, h=23 (small dim source text at bottom)

static TFT_eSPI    tft;
static TFT_eSprite spStatus(&tft);  // 240×10
static TFT_eSprite spTrans(&tft);   // 240×100
static TFT_eSprite spSrc(&tft);     // 240×23

static const int ST_H = 10;
static const int TR_Y = 11, TR_H = 100;
static const int SR_Y = 112, SR_H = 23;

// Word-wrap text inside sprite. rightAlign=true right-justifies each line.
static void drawWrapped(TFT_eSprite& sp, const String& text,
                        int x0, int y0, int maxW, int maxH,
                        bool rightAlign = false) {
    sp.setTextDatum(rightAlign ? TR_DATUM : TL_DATUM);
    int drawX = rightAlign ? (x0 + maxW) : x0;
    int lineH = sp.fontHeight() + 2;
    int y = y0, start = 0, len = (int)text.length();
    while (start < len && y + sp.fontHeight() <= maxH) {
        int lo = 1, hi = len - start, best = 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (sp.textWidth(text.substring(start, start + mid)) <= maxW) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        int end = start + best;
        if (end < len) {
            int sp2 = text.lastIndexOf(' ', end - 1);
            if (sp2 > start) end = sp2 + 1;
        }
        sp.drawString(text.substring(start, end), drawX, y);
        y += lineH;
        start = end;
        while (start < len && text[start] == ' ') start++;
    }
    sp.setTextDatum(TL_DATUM);
}

// Count lines that drawWrapped would produce (mirrors its logic exactly).
static int countWrappedLines(TFT_eSprite& sp, const String& text, int maxW, int maxH) {
    int lineH = sp.fontHeight() + 2;
    int y = 0, count = 0, start = 0, len = (int)text.length();
    while (start < len && y + sp.fontHeight() <= maxH) {
        int lo = 1, hi = len - start, best = 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (sp.textWidth(text.substring(start, start + mid)) <= maxW) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        int end = start + best;
        if (end < len) {
            int sp2 = text.lastIndexOf(' ', end - 1);
            if (sp2 > start) end = sp2 + 1;
        }
        count++;
        y += lineH;
        start = end;
        while (start < len && text[start] == ' ') start++;
    }
    return count;
}

void DisplayUI::wakeDisplay() {
    if (!s_displayOn) { digitalWrite(PIN_TFT_BL, HIGH); s_displayOn = true; }
}

void DisplayUI::sleepDisplay() {
    if (s_displayOn) { digitalWrite(PIN_TFT_BL, LOW); s_displayOn = false; }
}

void DisplayUI::begin() {
    pinMode(PIN_TFT_BL, OUTPUT);
    digitalWrite(PIN_TFT_BL, HIGH);
    tft.init();
    tft.setRotation(1);
    tft.fillScreen(COL_BG);

    spStatus.setColorDepth(16); spStatus.createSprite(DISP_W, ST_H);
    spTrans.setColorDepth(16);  spTrans.createSprite(DISP_W, TR_H);
    spSrc.setColorDepth(16);    spSrc.createSprite(DISP_W, SR_H);

    spTrans.loadFont(font_latin28);
    spSrc.loadFont(font_latin10);

    // Permanent divider between translation and transcript
    tft.drawFastHLine(0, SR_Y - 1, DISP_W, COL_DIVIDER);

    drawReady();
}

void DisplayUI::drawStatusBar(bool linked) {
    if ((int8_t)linked == s_statusLast) return;
    s_statusLast = (int8_t)linked;
    spStatus.fillSprite(COL_BG);
    spStatus.fillCircle(DISP_W - 7, ST_H / 2, 3, linked ? COL_OK : COL_DIM);
    spStatus.pushSprite(0, 0);
}

void DisplayUI::drawTranslation(const String& text) {
    spTrans.fillSprite(COL_BG);
    spTrans.setTextColor(COL_FG, COL_BG);
    int xLeft = 8, maxW = DISP_W - 16;

    const uint8_t* fonts[] = {font_latin28, font_latin20, font_latin14};
    for (int i = 0; i < 3; i++) {
        spTrans.loadFont(fonts[i]);
        int lineH = spTrans.fontHeight() + 2;
        int totalLines = countWrappedLines(spTrans, text, maxW, 10000);
        if (totalLines <= TR_H / lineH || i == 2) {
            int lines = countWrappedLines(spTrans, text, maxW, TR_H);
            int startY = max(2, (TR_H - lines * lineH) / 2);
            drawWrapped(spTrans, text, xLeft, startY, maxW, TR_H, true);
            break;
        }
    }
    spTrans.pushSprite(0, TR_Y);
}

void DisplayUI::drawTranscript(const String& text) {
    spSrc.fillSprite(COL_BG);
    spSrc.setTextColor(COL_DIM, COL_BG);
    spSrc.setTextDatum(TL_DATUM);
    drawWrapped(spSrc, text, 4, 2, DISP_W - 8, SR_H);
    spSrc.pushSprite(0, SR_Y);
}

void DisplayUI::drawSearching(int ch) {
    spTrans.fillSprite(COL_BG);
    spTrans.setTextSize(1);
    spTrans.setTextColor(COL_DIM, COL_BG);
    spTrans.setTextDatum(MC_DATUM);
    char buf[32];
    if (ch > 0) snprintf(buf, sizeof(buf), "Scanning ch %d...", ch);
    else        snprintf(buf, sizeof(buf), "Scanning...");
    spTrans.drawString(buf, DISP_W / 2, TR_H / 2);
    spTrans.pushSprite(0, TR_Y);
    spSrc.fillSprite(COL_BG);
    spSrc.pushSprite(0, SR_Y);
    drawStatusBar(false);
}

void DisplayUI::drawReady() {
    spTrans.fillSprite(COL_BG);
    spTrans.pushSprite(0, TR_Y);
    spSrc.fillSprite(COL_BG);
    spSrc.pushSprite(0, SR_Y);
    drawStatusBar(false);
}
