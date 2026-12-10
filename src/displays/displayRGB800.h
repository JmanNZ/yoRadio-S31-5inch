#ifndef displayRGB800_h
#define displayRGB800_h
#pragma once

#include "../core/options.h"
#include "Arduino.h"
#include <Adafruit_GFX.h>
#include "fonts/bootlogo_cust128.h"  //bootlogo99x64.h
#include "fonts/dsfont_rgb800.h"   // clock fonts enlarged for 800x480

// Row-wise fill: the canvas is in PSRAM, and Adafruit_GFX::fillRect writes column by column (a cache miss per pixel).
static inline void fillRows16(uint16_t* buf, int stride, int bufH, int x, int y, int w, int h, uint16_t c) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > stride) w = stride - x;
  if (y + h > bufH) h = bufH - y;
  if (w <= 0 || h <= 0 || !buf) return;
  const uint32_t cc = ((uint32_t)c << 16) | c;
  for (int r = y; r < y + h; r++) {
    uint16_t* p = buf + r * stride + x;
    int n = w;
    if (((uintptr_t)p & 2) && n) { *p++ = c; n--; }
    for (; n >= 2; n -= 2, p += 2) *(uint32_t*)p = cc;
    if (n) *p = c;
  }
}
class Canvas : public GFXcanvas16 {
 public:
  using GFXcanvas16::GFXcanvas16;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override {
    if (getRotation()) { GFXcanvas16::fillRect(x, y, w, h, color); return; }
    fillRows16(getBuffer(), WIDTH, HEIGHT, x, y, w, h, color);
  }
};

class Arduino_GFX;

class yoDisplay : public Adafruit_GFX {
public:
  yoDisplay(); 
  bool begin();

  void setRotation(uint8_t r) override;
  void invertDisplay(bool i);
  void displayOn();
  void displayOff();

  void drawPixel(int16_t x, int16_t y, uint16_t color) override;
  void writePixel(int16_t x, int16_t y, uint16_t color) override { drawPixel(x, y, color); }
  void startWrite() override;
  void endWrite() override;
  void setAddrWindow(int16_t x, int16_t y, uint16_t w, uint16_t h);
  void writePixels(uint16_t *data, uint32_t len);
  void writeFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override;
  void writeFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override;
  void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;

  void fillScreen(uint16_t color) override;
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) override;
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t color) override { writeFastHLine(x, y, w, color); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t color) override { writeFastVLine(x, y, h, color); }
  void drawRGBBitmap(int16_t x, int16_t y, const uint16_t *bitmap, int16_t w, int16_t h);

  // Background picture (background.h). The theme background colour is "transparent" on screen:
  // fills/pixels in it restore the picture, and the keyed bitmap pushes replace it with the picture.
  bool bgOn() const;
  void bgRestore(int16_t x, int16_t y, int16_t w, int16_t h);
  void drawRGBBitmapKeyed(int16_t x, int16_t y, const uint16_t *bitmap, int16_t w, int16_t h);
  void drawRGBBitmapDarkKey(int16_t x, int16_t y, const uint16_t *bitmap, int16_t w, int16_t h); // black edges blend in (icons)
  void fillRectAlpha(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color, uint8_t alpha);   // over the picture
  void fillRoundRectAlpha(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t color, uint8_t alpha);
  // picture with alpha over the background picture; under: a fillRoundRectAlpha colour already there (alpha 0 = none)
  void drawRGBA(int16_t x, int16_t y, const uint16_t *rgb, const uint8_t *a, int16_t w, int16_t h, uint16_t under = 0, uint8_t underA = 0);

  Arduino_GFX* raw();

private:
  Arduino_GFX* _gfx;
  int16_t _win_x = 0, _win_y = 0;
  uint16_t _win_w = 0, _win_h = 0;
};

#include "widgets/widgets.h"
#include "widgets/pages.h"
#include "fonts/bootlogo99x64.h"

#ifndef LOGO_WIDTH
  #define LOGO_WIDTH  99
#endif
#ifndef LOGO_HEIGHT
  #define LOGO_HEIGHT 64
#endif

#if __has_include("conf/displayRGB800conf_custom.h")
  #include "conf/displayRGB800conf_custom.h"
#else
  #include "conf/displayRGB800conf.h"
#endif

#include "tools/commongfx.h"

extern DspCore dsp;

#endif
