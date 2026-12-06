#include "stationlist.h"
#if defined(STATION_LIST) && DSP_MODEL==DSP_RGB800
#include "dspcore.h"
#include "fonts/yo_freefonts.h"
#include "../core/config.h"
#include "../core/player.h"
#include <SPIFFS.h>
#include <esp_heap_caps.h>

struct Rect { int16_t x, y, w, h; };
static const Rect R_BACK = { 680,   8, 112,  84 };
static const Rect R_UP   = { 680, 106, 112, 150 };
static const Rect R_PAGE = { 680, 262, 112,  44 };
static const Rect R_DOWN = { 680, 312, 112, 158 };
static constexpr int ROWS = 7, PER_PAGE = ROWS * 2;
static Rect rowRect(int i) { return { (int16_t)(8 + (i / ROWS) * 332), (int16_t)(8 + (i % ROWS) * 67), 326, 60 }; }

static char*     list = nullptr;                        // the playlist file, in PSRAM
static uint32_t* pos = nullptr;                         // where each station's line starts (the index file)
static size_t    listLen = 0;
static int       count = 0, page = 0, current = 0;
static volatile bool stale = true, dirty = false;

void stListChanged() { stale = true; }
void stListInvalidate() { dirty = true; }

static uint8_t* readFile(const char* path, size_t& len) {
  len = 0;
  File f = config.SDPLFS()->open(path, "r");
  if (!f) return nullptr;
  size_t n = f.size();
  uint8_t* b = n ? (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM) : nullptr;
  if (b) len = f.read(b, n);
  f.close();
  return b;
}

static void load() {
  stale = false;
  free(list);
  free(pos);
  size_t n;
  list = (char*)readFile(REAL_PLAYL, listLen);
  pos = (uint32_t*)readFile(REAL_INDEX, n);
  count = list && pos ? n / 4 : 0;
}

static String name(int i) {                             // i: 0 = first station
  String s;
  for (size_t p = pos[i]; p < listLen && list[p] != '\t' && list[p] != '\n' && s.length() < BUFLEN; p++) s += list[p];
  s.trim();
  return s;
}

static int pages() { return max(1, (count + PER_PAGE - 1) / PER_PAGE); }
static bool in(const Rect& r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

static void text(const GFXfont* f, const String& s, int16_t x, const Rect& r, uint16_t fg, uint16_t bg) {
  dsp.setFont(f);
  dsp.setTextSize(1);
  dsp.setCursor(x, r.y + (r.h - yoFontHeight(f)) / 2 + yoBaselineOffset(f));
  yoPrintUtf8(dsp, s.c_str(), fg, bg, f);
  dsp.setFont();
}
static void centered(const String& s, const Rect& r, int w, uint16_t fg, uint16_t bg) {
  const GFXfont* f = yoScrollFont(0);
  text(f, s, r.x + (w - (int)yoStringWidth(f, s.c_str())) / 2, r, fg, bg);
}

static void drawRow(int i) {
  const Rect r = rowRect(i);
  const int n = page * PER_PAGE + i;
  const uint16_t c = config.theme.div;
  const bool cur = n + 1 == current;
  const uint16_t bg = cur && n < count ? c : config.theme.background;
  dsp.fillRect(r.x, r.y, r.w, r.h, bg);
  if (n >= count) return;
  if (!cur) dsp.drawRect(r.x, r.y, r.w, r.h, c);
  centered(String(n + 1), r, 52, cur ? config.theme.background : c, bg);
  const int w = r.w - 52 - 8;
  String s = name(n);
  const GFXfont* f = yoScrollFont(5);
  if (yoStringWidth(f, s.c_str()) > w) f = yoScrollFont(0);
  text(f, yoFit(f, s, w), r.x + 52, r, cur ? config.theme.background : config.theme.playlist[0], bg);
}

static void drawPage() {
  for (int i = 0; i < PER_PAGE; i++) drawRow(i);
  dsp.fillRect(R_PAGE.x, R_PAGE.y, R_PAGE.w, R_PAGE.h, config.theme.background);
  centered(String(page + 1) + " / " + String(pages()), R_PAGE, R_PAGE.w, config.theme.div, config.theme.background);
}

static void arrow(const Rect& r, int s) {
  const int x = r.x + r.w / 2, y = r.y + r.h / 2;
  dsp.drawRect(r.x, r.y, r.w, r.h, config.theme.div);
  dsp.fillTriangle(x, y + s * 28, x - 36, y - s * 28, x + 36, y - s * 28, config.theme.div);
}

static void drawAll() {
  dirty = false;
  dsp.drawRect(R_BACK.x, R_BACK.y, R_BACK.w, R_BACK.h, config.theme.div);
  centered("BACK", R_BACK, R_BACK.w, config.theme.div, config.theme.background);
  arrow(R_UP, -1);
  arrow(R_DOWN, 1);
  if (stale || !count) load();
  page = constrain(page, 0, pages() - 1);
  drawPage();
}

void stListOpen() {
  current = config.lastStation();
  page = current > 0 ? (current - 1) / PER_PAGE : 0;    // start where the playing station is
  drawAll();
}

void stListLoop() {
  if (dirty || stale) {
    dsp.fillRect(0, 0, dsp.width(), dsp.height(), config.theme.background);
    drawAll();
  } else if (current != config.lastStation()) {         // changed from the web page
    current = config.lastStation();
    drawPage();
  }
}

static void turn(int d) {                               // after the last page comes the first one
  page = (page + d + pages()) % pages();
  drawPage();
}

bool stListTap(int payload) {
  if (payload == STLIST_PREV) { turn(-1); return false; }
  if (payload == STLIST_NEXT) { turn(1); return false; }
  const int x = (uint32_t)payload >> 16, y = payload & 0xFFFF;
  if (in(R_BACK, x, y)) return true;
  if (in(R_UP, x, y))   { turn(-1); return false; }
  if (in(R_DOWN, x, y)) { turn(1); return false; }
  for (int i = 0; i < PER_PAGE; i++) {
    const int n = page * PER_PAGE + i + 1;
    if (n > count || !in(rowRect(i), x, y)) continue;
    if (n != config.lastStation() || !player.isRunning()) player.sendCommand({PR_PLAY, n});
    current = n;
    drawPage();                                         // show which one was hit
    return true;
  }
  return false;
}

bool stListHit(uint16_t x, uint16_t y) {                // a bit larger than the number itself
  StationNumConfig c = getstationNumConf();
  return x <= c.widget.left + c.dimension + 25 && y <= c.widget.top + c.dimension / 2 + 25;
}
#endif
