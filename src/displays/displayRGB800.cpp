#include "../core/options.h"
#if DSP_MODEL==DSP_RGB800

#include <Arduino.h>

#include "displayRGB800.h"
#include "../core/config.h"
#include "../core/spidog.h"

#include <Arduino_GFX_Library.h>
#include "background.h"
#include "modernui.h"
#include <esp_heap_caps.h>

// 800x480 parallel RGB565 panel (Guition JC8048F550C_I, ESP32-S31).
// Pins and timings from the Guition BSP (board_devices.yaml, display_lcd).
// esp_lcd data lines D0..D15 = B0-4, G0-5, R0-4. Set RGB_SWAP_RB if red/blue look swapped.
#ifndef RGB_SWAP_RB
  #define RGB_SWAP_RB 0
#endif
#if RGB_SWAP_RB
  #define RGB_B_PINS 4, 5, 0, 1, 6
  #define RGB_R_PINS 36, 37, 38, 39, 46
#else
  #define RGB_R_PINS 4, 5, 0, 1, 6
  #define RGB_B_PINS 36, 37, 38, 39, 46
#endif
// Built inside make_rgb800(): the global DspCore dsp (another .cpp) is constructed before this
// file's globals would be, so a file-scope "static ... = new ..." here is still NULL at that time.
static Arduino_RGB_Display* s_rgb;     // zero-initialised (no dynamic init), set below
const uint16_t* rgb800Framebuffer() { return s_rgb ? s_rgb->getFramebuffer() : nullptr; }   // 800x480 RGB565 (screenshot)
static Arduino_GFX* make_rgb800() {
  Arduino_ESP32RGBPanel* rgbpanel = new Arduino_ESP32RGBPanel(
    43 /*DE*/, 45 /*VSYNC*/, 44 /*HSYNC*/, 40 /*PCLK*/,
    RGB_R_PINS,                        /* R0..R4 */
    7, 35, 51, 50, 49, 48,             /* G0..G5 */
    RGB_B_PINS,                        /* B0..B4 */
    0 /*hsync_polarity*/, 8 /*hfp*/, 4 /*hpw*/, 8 /*hbp*/,
    0 /*vsync_polarity*/, 8 /*vfp*/, 4 /*vpw*/, 8 /*vbp*/,
    1 /*pclk_active_neg*/, 24000000 /*pclk*/);
  s_rgb = new Arduino_RGB_Display(800, 480, rgbpanel, 0 /*rotation*/, true /*auto_flush*/);
  return s_rgb;
}

//
// yoDisplay
//
yoDisplay::yoDisplay()
: Adafruit_GFX(800, 480), _gfx(make_rgb800()) { }

bool yoDisplay::begin() {
  sdog.begin();
  sdog.takeMutex();
  bool ok = (_gfx && _gfx->begin());
  sdog.giveMutex();
  return ok;
}

void yoDisplay::setRotation(uint8_t r) {
  if (_gfx) _gfx->setRotation(r);
  Adafruit_GFX::setRotation(r);
}

void yoDisplay::invertDisplay(bool i) {
  if (_gfx) _gfx->invertDisplay(i);
}

void yoDisplay::displayOn() {
  if (_gfx) _gfx->displayOn();
}

void yoDisplay::displayOff() {
  if (_gfx) _gfx->displayOff();
}

// ---- background picture: the theme background colour is transparent (shows the picture) ----
static inline bool isKey(uint16_t c) { return c == config.theme.background && bgPixels(); }
static uint16_t* scratch = nullptr;                    // composite rows before they go to the frame buffer
static constexpr int SCRATCH_PX = 800 * 24;
static uint16_t* getScratch() {
  if (!scratch) scratch = (uint16_t*)heap_caps_malloc(SCRATCH_PX * 2, MALLOC_CAP_SPIRAM);
  return scratch;
}
struct DspLock {                                       // sdog is not counted: only release what we took
  bool mine;
  DspLock() { mine = !(spiMutex && xSemaphoreGetMutexHolder(spiMutex) == xTaskGetCurrentTaskHandle()); if (mine) sdog.takeMutex(); }
  ~DspLock() { if (mine) sdog.giveMutex(); }
};
static bool clipRect(int16_t& x, int16_t& y, int16_t& w, int16_t& h) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > BG_W) w = BG_W - x;
  if (y + h > BG_H) h = BG_H - y;
  return w > 0 && h > 0;
}

bool yoDisplay::bgOn() const { return bgPixels() != nullptr; }

void yoDisplay::bgRestore(int16_t x, int16_t y, int16_t w, int16_t h) {
  const uint16_t* b = bgPixels();
  if (!_gfx) return;
  if (!b) { _gfx->fillRect(x, y, w, h, config.theme.background); return; }
  if (!clipRect(x, y, w, h)) return;
  DspLock l;
  _gfx->startWrite();
  if (x == 0 && w == BG_W) _gfx->draw16bitRGBBitmap(0, y, (uint16_t*)(b + y * BG_W), BG_W, h);
  else for (int r = 0; r < h; r++) _gfx->draw16bitRGBBitmap(x, y + r, (uint16_t*)(b + (y + r) * BG_W + x), w, 1);
  _gfx->endWrite();
}

void yoDisplay::drawRGBBitmapKeyed(int16_t x, int16_t y, const uint16_t *bitmap, int16_t w, int16_t h) {
  const uint16_t* b = bgPixels();
  uint16_t* sc = b ? getScratch() : nullptr;
  if (!sc || w <= 0 || h <= 0 || w > SCRATCH_PX) { drawRGBBitmap(x, y, bitmap, w, h); return; }
  const uint16_t k = config.theme.background;
  const int rows = max(1, SCRATCH_PX / w);
  DspLock l;
  _gfx->startWrite();
  for (int r0 = 0; r0 < h; r0 += rows) {
    const int n = min(rows, h - r0);
    for (int r = 0; r < n; r++) {
      const int sy = y + r0 + r;
      const uint16_t* src = bitmap + (r0 + r) * w;
      uint16_t* dst = sc + r * w;
      const bool rowIn = sy >= 0 && sy < BG_H;
      const uint16_t* brow = b + (rowIn ? sy : 0) * BG_W;
      for (int i = 0; i < w; i++) {
        const uint16_t c = src[i];
        const int sx = x + i;
        dst[i] = (c == k && rowIn && sx >= 0 && sx < BG_W) ? brow[sx] : c;
      }
    }
    _gfx->draw16bitRGBBitmap(x, y + r0, sc, w, n);
  }
  _gfx->endWrite();
}

void yoDisplay::drawRGBBitmapDarkKey(int16_t x, int16_t y, const uint16_t *bitmap, int16_t w, int16_t h) {
  const uint16_t* b = bgPixels();
  uint16_t* sc = b ? getScratch() : nullptr;
  if (!sc || w <= 0 || h <= 0 || w > SCRATCH_PX) { drawRGBBitmap(x, y, bitmap, w, h); return; }
  constexpr int T = 14;                                // brightness (0..63) below which pixels fade into the picture
  const int rows = max(1, SCRATCH_PX / w);
  DspLock l;
  _gfx->startWrite();
  for (int r0 = 0; r0 < h; r0 += rows) {
    const int n = min(rows, h - r0);
    for (int r = 0; r < n; r++) {
      const int sy = y + r0 + r;
      const uint16_t* src = bitmap + (r0 + r) * w;
      uint16_t* dst = sc + r * w;
      const bool rowIn = sy >= 0 && sy < BG_H;
      const uint16_t* brow = b + (rowIn ? sy : 0) * BG_W;
      for (int i = 0; i < w; i++) {
        const uint16_t c = src[i];
        const int sx = x + i;
        if (!rowIn || sx < 0 || sx >= BG_W) { dst[i] = c; continue; }
        const int v = max(max((c >> 11) << 1, (c >> 5) & 0x3F), (c & 0x1F) << 1);
        dst[i] = v >= T ? c : bgBlend565(brow[sx], c, (uint8_t)(v * 255 / T));
      }
    }
    _gfx->draw16bitRGBBitmap(x, y + r0, sc, w, n);
  }
  _gfx->endWrite();
}

void yoDisplay::fillRectAlpha(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color, uint8_t alpha) {
  fillRoundRectAlpha(x, y, w, h, 0, color, alpha);
}

void yoDisplay::fillRoundRectAlpha(int16_t x, int16_t y, int16_t w, int16_t h, int16_t rad, uint16_t color, uint8_t alpha) {
  const uint16_t* b = bgPixels();
  uint16_t* sc = getScratch();
  if (!_gfx) return;
  if (!b || !sc) {
    const uint16_t c = bgBlend565(config.theme.background, color, alpha);
    if (rad > 0) _gfx->fillRoundRect(x, y, w, h, rad, c); else _gfx->fillRect(x, y, w, h, c);
    return;
  }
  rad = min<int16_t>(rad, min(w, h) / 2);
  DspLock l;
  _gfx->startWrite();
  for (int j = 0; j < h; j++) {
    const int sy = y + j;
    if (sy < 0 || sy >= BG_H) continue;
    float inset = 0;
    if (rad > 0) {
      float dy = j < rad ? rad - j - 0.5f : (j >= h - rad ? j - (h - rad) + 0.5f : 0);
      if (dy > 0) inset = rad - sqrtf(max(0.0f, (float)rad * rad - dy * dy));
    }
    const int in = (int)inset;                        // whole pixels left out at each end
    const uint8_t edgeA = (uint8_t)(alpha * (1.0f - (inset - in)));
    int x0 = x + in, x1 = x + w - in;                 // [x0, x1)
    if (x0 < 0) x0 = 0;
    if (x1 > BG_W) x1 = BG_W;
    if (x1 <= x0) continue;
    const uint16_t* brow = b + sy * BG_W;
    for (int sx = x0; sx < x1; sx++) {
      const bool edge = rad > 0 && (sx == x + in || sx == x + w - in - 1) && inset > 0;
      sc[sx - x0] = bgBlend565(brow[sx], color, edge ? edgeA : alpha);
    }
    _gfx->draw16bitRGBBitmap(x0, sy, sc, x1 - x0, 1);
  }
  _gfx->endWrite();
}

void yoDisplay::drawRGBA(int16_t x, int16_t y, const uint16_t *rgb, const uint8_t *a, int16_t w, int16_t h, uint16_t under, uint8_t underA) {
  const uint16_t* b = bgPixels();
  uint16_t* sc = getScratch();
  if (!_gfx || !sc || w <= 0 || h <= 0 || w > SCRATCH_PX) return;
  DspLock l;
  _gfx->startWrite();
  for (int j = 0; j < h; j++) {
    const int sy = y + j;
    if (sy < 0 || sy >= BG_H) continue;
    for (int i = 0; i < w; i++) {
      const int sx = x + i;
      uint16_t back = b && sx >= 0 && sx < BG_W ? b[sy * BG_W + sx] : config.theme.background;
      if (underA) back = bgBlend565(back, under, underA);
      const uint8_t al = a[j * w + i];
      sc[i] = al == 255 ? rgb[j * w + i] : al ? bgBlend565(back, rgb[j * w + i], al) : back;
    }
    _gfx->draw16bitRGBBitmap(x, sy, sc, w, 1);
  }
  _gfx->endWrite();
}

void yoDisplay::drawPixel(int16_t x, int16_t y, uint16_t color) {
  if (!_gfx) return;
  if (isKey(color)) {
    if (x < 0 || y < 0 || x >= BG_W || y >= BG_H) return;
    color = bgPixels()[y * BG_W + x];
  }
  _gfx->drawPixel(x, y, color);
}

void yoDisplay::writeFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) {
  if (isKey(color)) { bgRestore(x, y, w, 1); return; }
  if (_gfx) _gfx->drawFastHLine(x, y, w, color);
}

void yoDisplay::writeFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) {
  if (isKey(color)) { bgRestore(x, y, 1, h); return; }
  if (_gfx) _gfx->drawFastVLine(x, y, h, color);
}

void yoDisplay::writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  if (isKey(color)) { bgRestore(x, y, w, h); return; }
  if (_gfx) _gfx->fillRect(x, y, w, h, color);
}

void yoDisplay::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
  writeFillRect(x, y, w, h, color);
}

void yoDisplay::fillScreen(uint16_t color) {
  if (isKey(color)) { bgRestore(0, 0, BG_W, BG_H); return; }
  if (_gfx) _gfx->fillScreen(color);
}

void yoDisplay::drawRGBBitmap(int16_t x, int16_t y,
                              const uint16_t *bitmap, int16_t w, int16_t h)
{
  sdog.takeMutex();
  if (_gfx) {
    _gfx->draw16bitRGBBitmap(x, y, const_cast<uint16_t*>(bitmap), w, h);
  }
  sdog.giveMutex();
}

Arduino_GFX* yoDisplay::raw() { return _gfx; }

//
// DspCore
//
DspCore::DspCore() : yoDisplay() { }

void DspCore::initDisplay() {
  begin();
  bgInit();
  cp437(true);
  setTextWrap(false);
  setTextSize(1);
  
  setRotation(config.store.flipscreen ? 0 : 2);
  invertDisplay(config.store.invertdisplay);
  fillScreen(0x0000);
}

void DspCore::clearDsp(bool black) {
  modernPrepare();                                 // decorations for the page that comes next
  fillScreen(black ? 0 : config.theme.background);
}

void DspCore::flip() {
  sdog.takeMutex();
  setRotation(config.store.flipscreen ? 0 : 2);
  sdog.giveMutex();
}

void DspCore::invert() {
  sdog.takeMutex();
  invertDisplay(config.store.invertdisplay);
  sdog.giveMutex();
}

void DspCore::sleep() {
  sdog.takeMutex();
  displayOff();
  sdog.giveMutex();
}

void DspCore::wake() {
  sdog.takeMutex();
  displayOn();
  sdog.giveMutex();
}

uint16_t DspCore::textWidth(const char *txt) {
  int16_t x1, y1;
  uint16_t w, h;
  getTextBounds((char*)txt, 0, 0, &x1, &y1, &w, &h);
  return w;
}

void yoDisplay::startWrite() { if (!sdog.isLocked()) sdog.takeMutex(); }
void yoDisplay::endWrite()   { if (sdog.isLocked())  sdog.giveMutex(); }

//
// --- HARDWARE CLIPPING ---
//
void yoDisplay::setAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h)
{
    _win_x = x;
    _win_y = y;
    _win_w = w;
    _win_h = h;
}

void yoDisplay::writePixels(uint16_t *data, uint32_t len)
{
    if (!_gfx || !_win_w || !_win_h || !data) return;
    drawRGBBitmapKeyed(_win_x, _win_y, data, _win_w, _win_h);   // off-screen buffers: background shows through
}

#endif // DSP_MODEL==DSP_RGB800
