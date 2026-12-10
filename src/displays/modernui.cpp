#include "../core/options.h"
#if DSP_MODEL==DSP_RGB800
#include "modernui.h"
#include "dspcore.h"
#include "background.h"
#include "../core/config.h"
#include "../core/display.h"
#include "../core/player.h"
#include "stationlist.h"
#include <Adafruit_GFX.h>

using namespace mui;

bool modernUI() { return config.store.vuLayout == 2 && bgPixels(); }

// ---- layout (800x480), see displayRGB800conf.h for the widget positions that go with it ----
static constexpr int BTN_Y = 410, BTN_H = 60, BTN_N = 4, BTN_W = 184, BTN_GAP = 13;
static int btnX(int b) { return 12 + b * (BTN_W + BTN_GAP); }
enum { B_LIST, B_PREV, B_PLAY, B_NEXT };

static int decorKey = -1;                          // what is painted into the background now
static int playDrawn = -1;                         // play/pause icon state on screen

static void glassBox(int x, int y, int w, int h, int r, uint8_t alpha = 150) {
  bgBlendRoundRect(x, y, w, h, r, PANEL, alpha);
  bgRoundRing(x, y, w, h, r, 2, EDGE, 230);
}

// --- icons painted into the background ---
static void globe(int cx, int cy, uint16_t c) {
  Adafruit_GFX& g = bgGfx();
  g.drawCircle(cx, cy, 11, c); g.drawCircle(cx, cy, 10, c);
  g.drawFastHLine(cx - 10, cy, 21, c);
  g.drawFastHLine(cx - 8, cy - 6, 17, c);
  g.drawFastHLine(cx - 8, cy + 6, 17, c);
  g.drawFastVLine(cx, cy - 10, 21, c);
  for (int a = 0; a < 360; a += 4) {                // meridian ellipse
    const float t = a * (float)M_PI / 180;
    g.drawPixel(cx + (int)lroundf(5.5f * cosf(t)), cy + (int)lroundf(10.5f * sinf(t)), c);
  }
}
static void speaker(int cx, int cy, uint16_t c) {
  Adafruit_GFX& g = bgGfx();
  g.fillRect(cx - 12, cy - 5, 7, 10, c);
  g.fillTriangle(cx - 6, cy - 5, cx + 2, cy - 12, cx + 2, cy + 12, c);
  g.fillTriangle(cx - 6, cy - 5, cx - 6, cy + 5, cx + 2, cy + 12, c);
  for (int r = 7; r <= 8; r++) for (int a = -45; a <= 45; a += 3) {
    const float t = a * (float)M_PI / 180;
    g.drawPixel(cx + 2 + (int)lroundf(r * cosf(t)), cy + (int)lroundf(r * sinf(t)), c);
    g.drawPixel(cx + 2 + (int)lroundf((r + 6) * cosf(t)), cy + (int)lroundf((r + 6) * sinf(t)), c);
  }
}
static void wifi(int cx, int cy, uint16_t c) {    // cy = bottom dot
  Adafruit_GFX& g = bgGfx();
  g.fillCircle(cx, cy, 2, c);
  for (int k = 1; k <= 3; k++) for (int r = k * 7 - 1; r <= k * 7; r++) for (int a = -135; a <= -45; a += 2) {
    const float t = a * (float)M_PI / 180;
    g.drawPixel(cx + (int)lroundf(r * cosf(t)), cy + (int)lroundf(r * sinf(t)), c);
  }
}
static void listIcon(int cx, int cy, uint16_t c) {
  for (int i = -1; i <= 1; i++) bgBlendRoundRect(cx - 20, cy + i * 11 - 3, 40, 6, 3, c, 255);
}
static void skipIcon(int cx, int cy, int dir, uint16_t c) {   // dir -1 = previous |<<, 1 = next >>|
  Adafruit_GFX& g = bgGfx();
  g.fillRect(dir < 0 ? cx - 20 : cx + 15, cy - 13, 5, 27, c);
  g.fillTriangle(cx + 15 * dir, cy, cx, cy - 13, cx, cy + 13, c);
  g.fillTriangle(cx, cy, cx - 15 * dir, cy - 13, cx - 15 * dir, cy + 13, c);
}

static void paintPlayerDecor() {
  // header: green line under the station name, with a soft glow
  for (int d = 1; d <= 4; d++) {
    bgBlendRoundRect(8, 57 - d, 784, 1, 0, GREEN, 70 / d);
    bgBlendRoundRect(8, 59 + d, 784, 1, 0, GREEN, 70 / d);
  }
  bgBlendRoundRect(8, 57, 784, 3, 1, GREEN, 255);
  // clock frame
  glassBox(236, 168, 436, 120, 18, 140);
  // date: lines left and right of it
  for (int i = 0; i < 230; i++) {
    const uint8_t a = (uint8_t)(220 * i / 230);
    bgBlendRoundRect(36 + i, 303, 1, 2, 0, CYAN, a / 2);
    bgBlendRoundRect(764 - i, 303, 1, 2, 0, CYAN, a / 2);
  }
  // status bar with icons
  glassBox(12, 362, 776, 40, 20, 130);
  globe(34, 382, WHITE);
  speaker(326, 382, WHITE);
  wifi(650, 392, WHITE);
  // control buttons
  for (int b = 0; b < BTN_N; b++) glassBox(btnX(b), BTN_Y, BTN_W, BTN_H, 16, 170);
  const int cy = BTN_Y + BTN_H / 2;
  listIcon(btnX(B_LIST) + BTN_W / 2, cy, WHITE);
  skipIcon(btnX(B_PREV) + BTN_W / 2, cy, -1, WHITE);
  skipIcon(btnX(B_NEXT) + BTN_W / 2, cy, 1, WHITE);
}

void modernPrepare() {
  const int key = (display.mode() == PLAYER && modernUI()) ? 1 : 0;
  playDrawn = -1;
  if (key == decorKey) return;
  decorKey = key;
  bgDecorReset();
  if (key == 1) paintPlayerDecor();
}

void modernLoop() {
  if (decorKey != 1 || display.mode() != PLAYER) return;
  const int st = player.isRunning() ? 1 : 0;
  if (st == playDrawn) return;
  playDrawn = st;
  const int cx = btnX(B_PLAY) + BTN_W / 2, cy = BTN_Y + BTN_H / 2;
  dsp.bgRestore(cx - 24, cy - 18, 48, 36);
  if (st) {                                       // playing: pause bars
    dsp.fillRoundRect(cx - 14, cy - 15, 10, 30, 3, GREEN);
    dsp.fillRoundRect(cx + 4, cy - 15, 10, 30, 3, GREEN);
  } else {
    dsp.fillTriangle(cx - 11, cy - 16, cx - 11, cy + 16, cx + 17, cy, GREEN);
  }
}

int modernButtonHit(uint16_t x, uint16_t y) {
  if (decorKey != 1 || y < BTN_Y - 4 || y >= BTN_Y + BTN_H + 8) return -1;
  for (int b = 0; b < BTN_N; b++)
    if (x >= btnX(b) - 6 && x < btnX(b) + BTN_W + 6) return b;
  return -1;
}

void modernButton(int b) {
  switch (b) {
    case B_LIST: display.putRequest(NEWMODE, STLIST); break;
    case B_PREV: player.prev(); break;
    case B_PLAY: player.sendCommand({PR_TOGGLE, 0}); break;
    case B_NEXT: player.next(); break;
  }
}
#endif
