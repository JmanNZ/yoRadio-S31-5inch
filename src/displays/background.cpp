#include "../core/options.h"
#if DSP_MODEL==DSP_RGB800
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "driver/jpeg_decode.h"
#include "background.h"
#include "fonts/rgb800/background_jpg.h"

#include <Adafruit_GFX.h>

static uint16_t* base = nullptr;                 // the decoded picture
static uint16_t* bg = nullptr;                   // picture + decorations (what the screen shows)

static bool shown = false;                       // boot / WiFi screens: plain colour (texts there aren't laid out for the picture)
const uint16_t* bgPixels() { return shown ? bg : nullptr; }
void bgShow() { shown = true; }

void bgDecorReset() { if (bg && base) memcpy(bg, base, BG_W * BG_H * 2); }

void bgPixel(int x, int y, uint16_t c, uint8_t a) {
  if (!bg || x < 0 || y < 0 || x >= BG_W || y >= BG_H) return;
  uint16_t& p = bg[y * BG_W + x];
  p = a == 255 ? c : bgBlend565(p, c, a);
}

void bgBlendRoundRect(int x, int y, int w, int h, int rad, uint16_t c, uint8_t a) {
  if (!bg || w <= 0 || h <= 0) return;
  rad = rad < 0 ? 0 : (rad > w / 2 ? w / 2 : (rad > h / 2 ? h / 2 : rad));
  for (int j = 0; j < h; j++) {
    float inset = 0;
    if (rad > 0) {
      float dy = j < rad ? rad - j - 0.5f : (j >= h - rad ? j - (h - rad) + 0.5f : 0);
      if (dy > 0) inset = rad - sqrtf(fmaxf(0.0f, (float)rad * rad - dy * dy));
    }
    const int in = (int)inset;
    const uint8_t ea = (uint8_t)(a * (1.0f - (inset - in)));
    for (int i = in; i < w - in; i++) {
      const bool edge = inset > 0 && (i == in || i == w - in - 1);
      bgPixel(x + i, y + j, c, edge ? ea : a);
    }
  }
}

static float roundInset(int j, int h, int rad) {   // pixels left out at each end of row j
  if (rad <= 0) return 0;
  float dy = j < rad ? rad - j - 0.5f : (j >= h - rad ? j - (h - rad) + 0.5f : 0);
  return dy > 0 ? rad - sqrtf(fmaxf(0.0f, (float)rad * rad - dy * dy)) : 0;
}

void bgRoundRing(int x, int y, int w, int h, int rad, int t, uint16_t c, uint8_t a) {
  if (!bg || w <= 2 * t || h <= 2 * t) return;
  for (int j = 0; j < h; j++) {
    const float oi = roundInset(j, h, rad);
    const int ji = j - t;
    const bool innerRow = ji >= 0 && ji < h - 2 * t;
    const float ii = innerRow ? roundInset(ji, h - 2 * t, rad - t) + t : w;   // inner span starts here
    for (int i = (int)oi; i < w - (int)oi; i++) {
      const float d = fminf(i + 0.5f, w - i - 0.5f);                     // distance from the nearer side
      float cov = fminf(1.0f, d - oi + 0.5f);                            // outer edge antialias
      if (innerRow) cov = fminf(cov, fmaxf(0.0f, ii - d + 0.5f));        // inner edge
      if (cov <= 0) continue;
      bgPixel(x + i, y + j, c, (uint8_t)(a * fminf(cov, 1.0f)));
    }
  }
}

class BgGfx : public Adafruit_GFX {
 public:
  BgGfx() : Adafruit_GFX(BG_W, BG_H) {}
  void drawPixel(int16_t x, int16_t y, uint16_t c) override { bgPixel(x, y, c); }
};
Adafruit_GFX& bgGfx() { static BgGfx g; return g; }

bool bgInit() {
  if (bg) return true;
  uint32_t t = micros();
  jpeg_decode_memory_alloc_cfg_t in = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER };
  jpeg_decode_memory_alloc_cfg_t o = { .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER };
  size_t inCap = 0, outCap = 0;
  uint8_t* src = (uint8_t*)jpeg_alloc_decoder_mem(BACKGROUND_JPG_LEN, &in, &inCap);
  uint8_t* rgb = (uint8_t*)jpeg_alloc_decoder_mem(BG_W * BG_H * 3, &o, &outCap);
  jpeg_decoder_handle_t jpeg = nullptr;
  jpeg_decode_engine_cfg_t eng = {};
  eng.timeout_ms = 500;
  esp_err_t e = (src && rgb) ? jpeg_new_decoder_engine(&eng, &jpeg) : ESP_ERR_NO_MEM;
  uint32_t got = 0;
  if (e == ESP_OK) {
    memcpy(src, BACKGROUND_JPG, BACKGROUND_JPG_LEN);
    jpeg_decode_cfg_t cfg = {};
    cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB888;
    cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
    cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
    e = jpeg_decoder_process(jpeg, &cfg, src, BACKGROUND_JPG_LEN, rgb, outCap, &got);
    jpeg_del_decoder_engine(jpeg);
  }
  if (e == ESP_OK && got >= (uint32_t)BG_W * BG_H * 3)
  {
    base = (uint16_t*)heap_caps_malloc(BG_W * BG_H * 2, MALLOC_CAP_SPIRAM);
    bg = (uint16_t*)heap_caps_malloc(BG_W * BG_H * 2, MALLOC_CAP_SPIRAM);
    if (!base || !bg) { free(base); free(bg); base = bg = nullptr; }
  }
  if (bg) {
    // Which byte is blue? The picture is mostly blue, so the channel with the larger sum is blue
    // (avoids guessing the decoder's RGB888 byte order).
    uint64_t s0 = 0, s2 = 0;
    for (int i = 0; i < BG_W * BG_H * 3; i += 3 * 7) { s0 += rgb[i]; s2 += rgb[i + 2]; }
    const int ri = s0 > s2 ? 2 : 0, bi = 2 - ri;
    // 4x4 ordered dither to RGB565: the dark gradient bands badly otherwise
    static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    for (int y = 0; y < BG_H; y++) {
      const uint8_t* p = rgb + y * BG_W * 3;
      uint16_t* q = base + y * BG_W;
      for (int x = 0; x < BG_W; x++, p += 3) {
        const int d = bayer[(y & 3) * 4 + (x & 3)];          // 0..15
        int r = p[ri] + (d >> 1), g = p[1] + (d >> 2), b = p[bi] + (d >> 1);   // 8/16 steps of 5-bit, 4/16 of 6-bit
        r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
        q[x] = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
      }
    }
  }
  bgDecorReset();
  free(src);
  free(rgb);
  log_i("[BG] background %s (%s, %lu us)", bg ? "ready" : "OFF", esp_err_to_name(e), micros() - t);
  return bg != nullptr;
}
#endif
