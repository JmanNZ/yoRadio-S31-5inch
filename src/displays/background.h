#pragma once
// yoRadio-S31: full-screen background picture (tools/gen_background.py -> fonts/rgb800/background_jpg.h).
// Decoded once at boot into PSRAM (800x480 RGB565, screen coordinates, dithered).
// The display treats the theme background colour as "transparent": anything filled or drawn in it
// shows this picture instead (see yoDisplay in displayRGB800.cpp).
#include <stdint.h>

bool bgInit();                                  // decode; false = no picture (plain colour as before)
const uint16_t* bgPixels();                     // what the screen restores: picture + decorations; nullptr when off
void bgShow();                                  // switch the picture on (Display::_start, once WiFi is up)
static constexpr int BG_W = 800, BG_H = 480;

// Decorations (static frames, icons) painted INTO the background, so widgets that erase themselves
// restore them too. Reset, paint, then repaint the screen (fillScreen with the theme background).
void bgDecorReset();                            // back to the plain picture
void bgBlendRoundRect(int x, int y, int w, int h, int r, uint16_t c, uint8_t a);   // a 255 = solid
void bgPixel(int x, int y, uint16_t c, uint8_t a = 255);
void bgRoundRing(int x, int y, int w, int h, int r, int t, uint16_t c, uint8_t a);  // border only, t px thick
class Adafruit_GFX;
Adafruit_GFX& bgGfx();                          // Adafruit_GFX drawing into the decorations (lines, circles, text)

static inline uint16_t bgBlend565(uint16_t back, uint16_t col, uint8_t a) {   // a: 0 = back .. 255 = col
  uint32_t rb = back & 0xF81F, g = back & 0x07E0;
  uint32_t rb2 = col & 0xF81F, g2 = col & 0x07E0;
  rb = (rb + (((rb2 - rb) * (a >> 3)) >> 5)) & 0xF81F;
  g  = (g  + (((g2  - g ) * (a >> 2)) >> 6)) & 0x07E0;
  return rb | g;
}
