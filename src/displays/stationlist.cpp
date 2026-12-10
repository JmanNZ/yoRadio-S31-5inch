#include "stationlist.h"
#if defined(STATION_LIST) && DSP_MODEL==DSP_RGB800
#include "dspcore.h"
#include "fonts/yo_freefonts.h"
#include "../core/config.h"
#include "../core/player.h"
#include <SPIFFS.h>
#include <esp_heap_caps.h>

#include "../core/network.h"
#include "modernui.h"
#include "../core/sdstore.h"
#include "../plugins/stationlogo/stationlogo.h"

// Layout follows the user's mockup (StationList.jpeg): header with antenna + clock, 2 x 7 glass rows
// over the background picture, buttons on the right.
struct Rect { int16_t x, y, w, h; };
static const Rect R_BACK = { 682,  64, 106,  70 };
static const Rect R_UP   = { 682, 160, 106,  92 };
static const Rect R_PAGE = { 682, 262, 106,  36 };
static const Rect R_DOWN = { 682, 308, 106,  92 };
static const Rect R_CLOCK = { 640,  8, 152,  46 };
static constexpr int ROWS = 7, PER_PAGE = ROWS * 2;
static Rect rowRect(int i) { return { (int16_t)(12 + (i / ROWS) * 334), (int16_t)(66 + (i % ROWS) * 57), 324, 50 }; }

using mui::rgb;
static constexpr uint16_t C_PANEL = mui::PANEL, C_EDGE = mui::EDGE, C_GREEN = mui::GREEN, C_GREEN2 = mui::GREEN2,
                          C_CYAN = mui::CYAN, C_WHITE = mui::WHITE, C_DIM = mui::DIM, C_DISC = mui::DISC;
static int lastMinute = -1;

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

// transparent text (fg only), vertically centred in [y, y+h)
static void text(const GFXfont* f, const String& s, int16_t x, int16_t y, int16_t h, uint16_t fg) {
  dsp.setFont(f);
  dsp.setTextSize(1);
  dsp.setCursor(x, y + (h - yoFontHeight(f)) / 2 + yoBaselineOffset(f));
  yoPrintUtf8(dsp, s.c_str(), fg, fg, f);
  dsp.setFont();
}
static void centered(const GFXfont* f, const String& s, const Rect& r, uint16_t fg) {
  text(f, s, r.x + (r.w - (int)yoStringWidth(f, s.c_str())) / 2, r.y, r.h, fg);
}

static void panel(const Rect& r, int rad, uint8_t alpha = 190) {        // glass box with a thin border
  dsp.fillRoundRectAlpha(r.x, r.y, r.w, r.h, rad, C_EDGE, 255);
  dsp.fillRoundRectAlpha(r.x + 1, r.y + 1, r.w - 2, r.h - 2, rad - 1, C_PANEL, alpha);
}

static void drawRow(int i) {
  const Rect r = rowRect(i);
  const int n = page * PER_PAGE + i;
  dsp.bgRestore(r.x - 5, r.y - 4, r.w + 10, r.h + 8);                 // incl. the glow margin
  if (n >= count) return;
  const bool cur = n + 1 == current;
  if (cur) {
    dsp.fillRoundRectAlpha(r.x - 4, r.y - 4, r.w + 8, r.h + 8, 15, C_GREEN, 50);   // glow
    dsp.fillRoundRectAlpha(r.x - 2, r.y - 2, r.w + 4, r.h + 4, 13, C_GREEN, 120);
    dsp.fillRoundRectAlpha(r.x, r.y, r.w, r.h, 11, C_GREEN, 255);                  // border
    dsp.fillRoundRectAlpha(r.x + 2, r.y + 2, r.w - 4, r.h - 4, 9, C_GREEN2, 150);  // fill
  } else {
    panel(r, 11);
  }
  const int cy = r.y + r.h / 2;
  dsp.fillCircle(r.x + 28, cy, 18, C_DISC);
  const GFXfont* nf = yoScrollFont(n + 1 > 9 ? 6 : 2);        // two digits must fit the 36 px disc
  const String num(n + 1);
  text(nf, num, r.x + 28 - (int)yoStringWidth(nf, num.c_str()) / 2, r.y, r.h, cur ? C_GREEN : C_WHITE);
  int nameX = r.x + 56;
  if (sdStoreReady()) {                                       // logo column (mockup), empty when there is none (yet)
    static uint8_t* lb = (uint8_t*)heap_caps_malloc(LOGO_LIST_W * LOGO_LIST_H * 3, MALLOC_CAP_SPIRAM);
    LogoImg L;
    if (lb && stationLogoList(name(n).c_str(), lb, L))
      dsp.drawRGBA(r.x + 52 + (LOGO_LIST_W - L.w) / 2, r.y + (r.h - L.h) / 2, L.rgb, L.a, L.w, L.h,
                   cur ? C_GREEN2 : C_PANEL, cur ? 150 : 190);
    nameX = r.x + 52 + LOGO_LIST_W + 8;
  }
  const int w = r.x + r.w - 12 - nameX;                       // no signal bars: the name gets the room
  String s = name(n);
  const GFXfont* f = yoScrollFont(1);
  if (yoStringWidth(f, s.c_str()) > w) f = yoScrollFont(5);
  text(f, yoFit(f, s, w), nameX, r.y, r.h, C_WHITE);
}

static void drawPage() {
  for (int i = 0; i < PER_PAGE; i++) drawRow(i);
  dsp.bgRestore(R_PAGE.x, R_PAGE.y, R_PAGE.w, R_PAGE.h);
  centered(yoScrollFont(3), String(page + 1) + " / " + String(pages()), R_PAGE, C_CYAN);
}

static void arrowButton(const Rect& r, int s) {           // s: -1 up, 1 down
  panel(r, 14);
  const int x = r.x + r.w / 2, y = r.y + r.h / 2;
  dsp.fillTriangle(x, y + s * 22, x - 34, y - s * 18, x + 34, y - s * 18, rgb(150, 190, 240));
  dsp.fillTriangle(x, y + s * 22, x - 26, y - s * 13, x + 26, y - s * 13, rgb(225, 238, 255));
}

static void waves(int cx, int cy, int rr, uint16_t c) {  // "(" and ")" arcs, +-50 degrees
  for (int a = -50; a <= 50; a += 2) {
    const float t = a * (float)M_PI / 180.0f;
    const int dx = (int)lroundf(cosf(t) * rr), dy = (int)lroundf(sinf(t) * rr);
    dsp.drawPixel(cx + dx, cy + dy, c);
    dsp.drawPixel(cx - dx, cy + dy, c);
  }
}

static void antenna(int cx, int cy, uint16_t c) {
  for (int d = -1; d <= 1; d++) {                         // mast: two legs + cross bar, 3 px thick
    dsp.drawLine(cx + d, cy - 2, cx - 11 + d, cy + 22, c);
    dsp.drawLine(cx + d, cy - 2, cx + 11 + d, cy + 22, c);
  }
  dsp.drawLine(cx - 6, cy + 12, cx + 6, cy + 12, c);
  dsp.fillCircle(cx, cy - 6, 5, c);
  for (int rr = 12; rr <= 14; rr++) waves(cx, cy - 6, rr, c);
  for (int rr = 21; rr <= 23; rr++) waves(cx, cy - 6, rr, c);
}

static void drawClock() {
  lastMinute = network.timeinfo.tm_min;
  dsp.bgRestore(R_CLOCK.x, R_CLOCK.y, R_CLOCK.w, R_CLOCK.h);
  const int cx = R_CLOCK.x + 20, cy = R_CLOCK.y + R_CLOCK.h / 2;
  for (int rr = 13; rr <= 15; rr++) dsp.drawCircle(cx, cy, rr, C_WHITE);
  dsp.fillRect(cx - 1, cy - 9, 3, 10, C_WHITE);
  dsp.fillRect(cx - 1, cy - 1, 8, 3, C_WHITE);
  char t[8];
  strftime(t, sizeof(t), config.store.hours12 ? "%I:%M" : "%H:%M", &network.timeinfo);
  text(yoScrollFont(4), t, cx + 26, R_CLOCK.y, R_CLOCK.h, C_WHITE);
}

static void drawAll() {
  dirty = false;
  antenna(48, 30, C_CYAN);
  text(yoScrollFont(4), "Select Radio Station", 96, 6, 50, C_WHITE);
  drawClock();
  panel(R_BACK, 14);
  {
    const int x = R_BACK.x + 12, y = R_BACK.y + R_BACK.h / 2;
    for (int d = 0; d < 3; d++) {                        // thick "<"
      dsp.drawLine(x + 10 + d, y - 13, x + d, y, C_WHITE);
      dsp.drawLine(x + d, y, x + 10 + d, y + 13, C_WHITE);
    }
    const GFXfont* bf = yoScrollFont(2);
    const int bx = R_BACK.x + 30, bw = R_BACK.w - 30 - 6;    // text centred in what is left of the button
    text(bf, "BACK", bx + (bw - (int)yoStringWidth(bf, "BACK")) / 2, R_BACK.y, R_BACK.h, C_WHITE);
  }
  arrowButton(R_UP, -1);
  arrowButton(R_DOWN, 1);
  if (stale || !count) load();
  page = constrain(page, 0, pages() - 1);
  drawPage();
}

static volatile bool logosNew = false;
void stListLogos() { logosNew = true; }

void stListOpen() {
  current = config.lastStation();
  page = current > 0 ? (current - 1) / PER_PAGE : 0;    // start where the playing station is
  drawAll();
}

void stListLoop() {
  if (dirty || stale) {
    dsp.fillRect(0, 0, dsp.width(), dsp.height(), config.theme.background);
    drawAll();
  } else if (logosNew) {
    logosNew = false;
    drawPage();
  } else if (current != config.lastStation()) {         // changed from the web page
    current = config.lastStation();
    drawPage();
  } else if (network.timeinfo.tm_min != lastMinute) {
    drawClock();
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
