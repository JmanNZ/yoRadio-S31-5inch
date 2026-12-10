#include "stationlogo.h"
#if DSP_MODEL==DSP_RGB800 && defined(CONFIG_IDF_TARGET_ESP32S31) && defined(ALBUM_ART)
#include <Arduino.h>
#include <vector>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <SD.h>
#include <algorithm>
#include "../../AsyncWebServer/ESPAsyncWebServer.h"
#include <PNGdec.h>
#include <JPEGDEC.h>
#include <esp_heap_caps.h>
#include "../../pluginsManager/pluginsManager.h"
#include "../../core/config.h"
#include "../../core/display.h"
#include "../../core/player.h"
#include "../../core/sdstore.h"
#include "../../core/health.h"
#include "../albumart/albumart.h"

// ---------------------------------------------------------------- settings
static constexpr size_t DL_CAP   = 512 * 1024;        // favicon download / JSON answer
static constexpr int    SRC_MAX  = 1024;              // largest picture decoded (JPEGs are scaled down to this)
static constexpr int    MIN_SRC  = 48;                // smaller favicons look bad blown up: treated as "no logo"
static constexpr int    MAIN_MAX = 160;               // largest picture written (buffer size)
static constexpr uint32_t PREFETCH_GAP_MS = 15000;    // background pass: at most one station every 15 s
static constexpr uint32_t QUIET_MS = 30000;           // ... and not within 30 s of a station change
static const char* const HOSTS[] = { "de1.api.radio-browser.info", "fi1.api.radio-browser.info", "de2.api.radio-browser.info" };
static const char* const DIR = "/logos", *CACHE = "/logos/.cache";

// ---------------------------------------------------------------- state
static uint8_t*  dl = nullptr;                        // PSRAM
static size_t    dlLen = 0;
struct Slot { LogoImg img; uint16_t* rgb; uint8_t* a; LogoImg big; uint16_t* bigRgb; uint8_t* bigA; };
static Slot slot[2];
static volatile int shownSlot = -1;                   // -1 = none
static volatile uint32_t logoGen = 0;
static TaskHandle_t task = nullptr;
static SemaphoreHandle_t mtx = nullptr;
static char wantName[BUFLEN] = "", wantUrl[BUFLEN] = "";   // "" = nothing playing
static uint32_t* rgba = nullptr;                      // decoded source, allocated per picture
static int srcW = 0, srcH = 0;
static int srcOrigMax = 0;                            // size of the picture before any scaling (the MIN_SRC test)

// ---------------------------------------------------------------- display side
const LogoImg* stationLogoMain() {
  const int s = shownSlot;
  return s >= 0 ? &slot[s].img : nullptr;
}
uint32_t stationLogoKey() { return shownSlot < 0 ? 0 : logoGen; }
const LogoImg* stationLogoBig() {
  const int s = shownSlot;
  return s >= 0 && slot[s].big.w ? &slot[s].big : nullptr;
}
static constexpr size_t WRITE_PX = (size_t)LOGO_BIG_W * LOGO_BIG_H > (size_t)MAIN_MAX * MAIN_MAX ? (size_t)LOGO_BIG_W * LOGO_BIG_H : (size_t)MAIN_MAX * MAIN_MAX;

// ---------------------------------------------------------------- files
static uint32_t fnv(const char* s) { uint32_t h = 2166136261u; for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; } return h; }
static String cachePath(const char* name, int w, int h) {
  char b[64]; snprintf(b, sizeof b, "%s/%08lx_%dx%d.lgo", CACHE, (unsigned long)fnv(name), w, h); return b;
}
static String missPath(const char* name) { char b[48]; snprintf(b, sizeof b, "%s/%08lx.none", CACHE, (unsigned long)fnv(name)); return b; }
static bool sdExists(const String& p);
// "No logo" note: favicon URL, reason, time written (epoch). It expires, so a passing failure isn't forever:
// a definite answer ("radio-browser has none", "too small", unreadable picture) after 7 days, a failed download after 6 hours.
static bool noteFresh(const char* name) {
  if (!sdExists(missPath(name))) return false;
  File f = SD.open(missPath(name), "r");
  if (!f) return false;
  String fav = f.readStringUntil('\n'), why = f.readStringUntil('\n'), when = f.readStringUntil('\n');
  f.close();
  const time_t now = time(nullptr), t = (time_t)when.toInt();
  if (now < 1700000000) return true;                  // no clock yet: trust the note
  if (t < 1700000000) return false;                   // note from before notes had a time: try again once
  const bool definite = !why.startsWith("download failed");
  return now - t < (definite ? 7 * 86400 : 6 * 3600);
}
static String fileName(const char* name) {           // station name -> allowed FAT file name
  String n = name;
  for (int i = 0; i < (int)n.length(); i++) if (strchr("\\/:*?\"<>|", n[i])) n.setCharAt(i, '_');
  n.trim();
  return n;
}
// The SD library waits for the card by spinning (up to ~3 s per sector, no yield): a hung card would starve
// core 0 into the task watchdog. Any card operation that takes this long switches the card off (sdStoreFault).
static constexpr uint32_t SD_SLOW_MS = 2500;
struct SdTime {
  const char* what; uint32_t t = millis();
  explicit SdTime(const char* w) : what(w) {}
  ~SdTime() { if (millis() - t > SD_SLOW_MS) sdStoreFault(what); }
};
static bool sdExists(const String& p) { SdTime g("exists"); return sdStoreReady() && SD.exists(p); }

static String overridePath(const char* name, size_t& size) {  // the user's own picture, "" = none
  const String n = fileName(name);
  size = 0;
  if (n.isEmpty() || !sdStoreReady()) return "";
  SdTime g("own picture");
  for (const char* ext : { ".png", ".jpg", ".jpeg", ".PNG", ".JPG" }) {
    String p = String(DIR) + "/" + n + ext;
    File f = SD.open(p, "r");
    if (f) { size = f.size(); f.close(); return p; }
  }
  return "";
}

struct LgoHead { char magic[4]; uint16_t w, h; uint32_t tag; };   // tag: size of the user's picture it came from, 0 = downloaded

static bool readLgo(const String& path, int maxW, int maxH, uint16_t* rgb, uint8_t* a, LogoImg& out, uint32_t* tag = nullptr) {
  if (!sdStoreReady()) return false;
  SdTime g("read logo");
  File f = SD.open(path, "r");
  if (!f) return false;
  LgoHead hd;
  bool ok = f.read((uint8_t*)&hd, sizeof hd) == sizeof hd && !memcmp(hd.magic, "LGO1", 4) && hd.w && hd.h && hd.w <= maxW && hd.h <= maxH;
  const size_t n = ok ? (size_t)hd.w * hd.h : 0;
  ok = ok && f.read((uint8_t*)rgb, n * 2) == n * 2 && f.read(a, n) == n;
  f.close();
  if (!ok) return false;
  out.w = hd.w; out.h = hd.h; out.rgb = rgb; out.a = a;
  if (tag) *tag = hd.tag;
  return true;
}

// Station list logos are kept in PSRAM: the display task never touches the card (a slow or hung card froze the
// screen and once tripped the task watchdog). A miss is queued for the logo task, which redraws the list.
static constexpr size_t LIST_PX = LOGO_LIST_W * LOGO_LIST_H;
struct ListEnt { uint32_t key; uint16_t w, h; uint8_t* px; };   // px: RGB565 [LIST_PX], alpha [LIST_PX]; w = 0: none
static std::vector<ListEnt> listCache;                // under mtx
static std::vector<uint32_t> listWantKey;             // under mtx
static std::vector<String> listWant;

static void listForgetAll() {
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto& e : listCache) free(e.px);
  listCache.clear();
  xSemaphoreGive(mtx);
}

// Logo task: read the list size logo of this station from the card into the RAM cache.
static bool listLoad(const String& name) {
  uint8_t* px = (uint8_t*)heap_caps_malloc(LIST_PX * 3, MALLOC_CAP_SPIRAM);
  if (!px) return false;
  LogoImg img;
  const bool ok = readLgo(cachePath(name.c_str(), LOGO_LIST_W, LOGO_LIST_H), LOGO_LIST_W, LOGO_LIST_H, (uint16_t*)px, px + LIST_PX * 2, img);
  if (!ok && !sdStoreReady()) { free(px); return false; }   // card trouble: don't remember "none"
  if (!ok) { free(px); px = nullptr; }
  const uint32_t key = fnv(name.c_str());
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool put = false;
  for (auto& e : listCache) if (e.key == key) { free(e.px); e = { key, ok ? img.w : (uint16_t)0, ok ? img.h : (uint16_t)0, px }; put = true; break; }
  if (!put && listCache.size() < 400) listCache.push_back({ key, ok ? img.w : (uint16_t)0, ok ? img.h : (uint16_t)0, px });
  else if (!put) free(px);
  xSemaphoreGive(mtx);
  return ok;
}

bool stationLogoList(const char* name, uint8_t* buf, LogoImg& out) {
  if (!mtx || !name || !*name) return false;
  const uint32_t key = fnv(name);
  bool hit = false, known = false, ask = false;
  xSemaphoreTake(mtx, portMAX_DELAY);
  for (auto& e : listCache) if (e.key == key) {
    known = true;
    if (e.w) {
      memcpy(buf, e.px, LIST_PX * 3);
      out.w = e.w; out.h = e.h; out.rgb = (uint16_t*)buf; out.a = buf + LIST_PX * 2;
      hit = true;
    }
    break;
  }
  if (!known && sdStoreReady() && listWant.size() < 40 && std::find(listWantKey.begin(), listWantKey.end(), key) == listWantKey.end()) {
    listWant.push_back(name);
    listWantKey.push_back(key);
    ask = true;
  }
  xSemaphoreGive(mtx);
  if (ask && task) xTaskNotifyGive(task);
  return hit;
}

// ---------------------------------------------------------------- decoding into rgba (0xAABBGGRR)
static inline uint32_t px4(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { return r | (g << 8) | (b << 16) | ((uint32_t)a << 24); }

struct PngCtx { uint32_t trans; bool hasTrans; int s = 1; };   // s: keep every s-th line and pixel (big pictures)
static int pngLine(PNGDRAW* d) {
  if ((d->y & 31) == 31) vTaskDelay(1);
  const PngCtx* c = (const PngCtx*)d->pUser;
  if (d->y % c->s) return 1;
  const int oy = d->y / c->s;
  if (oy >= srcH) return 1;
  const uint8_t* p = d->pPixels;
  const int bpp = d->iBpp, w = min(d->iWidth, srcW * c->s);
  uint32_t* o = rgba + (size_t)oy * srcW;
  const int mask = (1 << (bpp < 8 ? bpp : 8)) - 1;
  auto sub = [&](int x) -> int { return (p[(x * bpp) >> 3] >> (8 - bpp - ((x * bpp) & 7))) & mask; };
  for (int x = 0; x < w; x += c->s) {
    uint8_t r, g, b, a = 255;
    switch (d->iPixelType) {
      case PNG_PIXEL_TRUECOLOR_ALPHA:
        if (bpp == 16) { r = p[x * 8]; g = p[x * 8 + 2]; b = p[x * 8 + 4]; a = p[x * 8 + 6]; }
        else { r = p[x * 4]; g = p[x * 4 + 1]; b = p[x * 4 + 2]; a = p[x * 4 + 3]; }
        break;
      case PNG_PIXEL_TRUECOLOR:
        if (bpp == 16) { r = p[x * 6]; g = p[x * 6 + 2]; b = p[x * 6 + 4]; }
        else {
          r = p[x * 3]; g = p[x * 3 + 1]; b = p[x * 3 + 2];
          if (c->hasTrans && (uint32_t)((r << 16) | (g << 8) | b) == c->trans) a = 0;
        }
        break;
      case PNG_PIXEL_GRAY_ALPHA:
        if (bpp == 16) { r = p[x * 4]; a = p[x * 4 + 2]; } else { r = p[x * 2]; a = p[x * 2 + 1]; }
        g = b = r;
        break;
      case PNG_PIXEL_GRAYSCALE: {
        int v = bpp == 16 ? p[x * 2] : bpp == 8 ? p[x] : sub(x) * 255 / mask;
        if (c->hasTrans && bpp <= 8 && (uint32_t)(bpp == 8 ? p[x] : sub(x)) == (c->trans & 0xFF)) a = 0;
        r = g = b = (uint8_t)v;
        break;
      }
      default: {                                      // indexed, 1/2/4/8 bit
        const int i = bpp == 8 ? p[x] : sub(x);
        r = d->pPalette[i * 3]; g = d->pPalette[i * 3 + 1]; b = d->pPalette[i * 3 + 2];
        if (d->iHasAlpha) a = d->pPalette[768 + i];
      }
    }
    o[x / c->s] = px4(r, g, b, a);
  }
  return 1;
}

static int jpgBlock(JPEGDRAW* d) {
  for (int j = 0; j < d->iHeight; j++) {
    const int y = d->y + j;
    if (y >= srcH) break;
    for (int i = 0; i < d->iWidth; i++) {
      const int x = d->x + i;
      if (x >= srcW) break;
      const uint16_t c = d->pPixels[j * d->iWidth + i];
      rgba[(size_t)y * srcW + x] = px4(((c >> 11) & 0x1F) * 255 / 31, ((c >> 5) & 0x3F) * 255 / 63, (c & 0x1F) * 255 / 31, 255);
    }
  }
  return 1;
}

static bool allocSrc(int w, int h) {
  free(rgba);
  rgba = nullptr;
  if (w < 1 || h < 1 || w > SRC_MAX || h > SRC_MAX) return false;
  rgba = (uint32_t*)heap_caps_calloc((size_t)w * h, 4, MALLOC_CAP_SPIRAM);
  srcW = w; srcH = h;
  return rgba != nullptr;
}

static bool decodeAny(const uint8_t* data, size_t len, const char*& why);
static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// .ico: the biggest picture in it; a PNG inside (usual for big icons) or a 24/32-bit bitmap with its mask.
static bool decodeIco(const uint8_t* d, size_t len, const char*& why) {
  why = "ICO: nothing usable";
  const int n = d[4] | (d[5] << 8);
  int best = -1; uint32_t bestScore = 0;
  for (int i = 0; i < n && 6 + 16 * (size_t)(i + 1) <= len; i++) {
    const uint8_t* e = d + 6 + 16 * i;
    const uint32_t w = e[0] ? e[0] : 256, bpp = e[6] | (e[7] << 8), sz = rd32(e + 8), off = rd32(e + 12);
    if (!sz || off >= len || sz > len - off) continue;
    const uint32_t score = w * 64 + bpp;
    if (score > bestScore) { bestScore = score; best = i; }
  }
  if (best < 0) return false;
  const uint8_t* e = d + 6 + 16 * best;
  const uint8_t* p = d + rd32(e + 12);
  const size_t sz = rd32(e + 8);
  if (sz > 8 && !memcmp(p, "\x89PNG", 4)) return decodeAny(p, sz, why);
  if (sz < 40 || rd32(p) < 40) return false;
  const int W = (int)rd32(p + 4), H = (int)rd32(p + 8) / 2, bpp = p[14] | (p[15] << 8);
  if (rd32(p + 16) != 0 || (bpp != 32 && bpp != 24) || W < 1 || H < 1) { why = "ICO: unsupported bitmap"; return false; }
  const size_t row = ((size_t)W * bpp + 31) / 32 * 4, mrow = ((size_t)W + 31) / 32 * 4, hs = rd32(p);
  const uint8_t* px = p + hs;
  const uint8_t* mask = px + row * H;
  if (hs + row * H > sz) { why = "ICO: short bitmap"; return false; }
  const bool haveMask = hs + row * H + mrow * H <= sz;
  bool alphaUsed = false;
  if (bpp == 32) for (int y = 0; y < H && !alphaUsed; y++) for (int x = 0; x < W; x++) if (px[y * row + x * 4 + 3]) { alphaUsed = true; break; }
  if (!allocSrc(W, H)) { why = "ICO too large"; return false; }
  srcOrigMax = max(W, H);
  for (int y = 0; y < H; y++) {
    const uint8_t* s = px + (H - 1 - y) * row;        // bottom row first
    const uint8_t* m = mask + (H - 1 - y) * mrow;
    for (int x = 0; x < W; x++) {
      const uint8_t* q = s + x * (bpp / 8);
      uint8_t a = 255;
      if (bpp == 32 && alphaUsed) a = q[3];
      else if (haveMask && (m[x >> 3] & (0x80 >> (x & 7)))) a = 0;
      rgba[y * W + x] = px4(q[2], q[1], q[0], a);
    }
  }
  return true;
}

// Decode dl[0..len) (PNG, JPEG or ICO) into rgba. why: reason for the log when it fails.
static bool decodeAny(const uint8_t* data, size_t len, const char*& why) {
  why = "unknown format";
  if (len > 8 && !memcmp(data, "\x89PNG", 4)) {
    PNG* png = new PNG();                              // ~60 KB: PSRAM (malloc > 1 KB goes there)
    bool ok = false;
    if (png->openRAM((uint8_t*)data, (int)len, pngLine) == PNG_SUCCESS) {
      srcOrigMax = max(png->getWidth(), png->getHeight());
      PngCtx c;
      c.hasTrans = png->getTransparentColor() != 0xFFFFFFFF && png->getPixelType() != PNG_PIXEL_INDEXED;
      c.trans = png->getTransparentColor();
      const int w = png->getWidth(), h = png->getHeight();
      while ((w + c.s - 1) / c.s > SRC_MAX || (h + c.s - 1) / c.s > SRC_MAX) c.s++;
      if (png->isInterlaced()) why = "interlaced PNG";
      else if (w > 4000 || !allocSrc((w + c.s - 1) / c.s, (h + c.s - 1) / c.s)) why = "PNG too large";
      else ok = png->decode(&c, 0) == PNG_SUCCESS;
      if (!ok && rgba) why = "PNG decode error";
      png->close();
    } else why = "bad PNG";
    delete png;
    return ok;
  }
  if (len > 4 && data[0] == 0xFF && data[1] == 0xD8) {
    JPEGDEC* jpg = new JPEGDEC();
    bool ok = false;
    if (jpg->openRAM((uint8_t*)data, (int)len, jpgBlock)) {
      int w = jpg->getWidth(), h = jpg->getHeight(), opt = 0, s = 1;
      if (jpg->getJPEGType() == JPEG_MODE_PROGRESSIVE) s = 8;   // JPEGDEC decodes only the DC part of these: 1/8 size
      else {
        while ((w / s > SRC_MAX || h / s > SRC_MAX) && s < 8) s *= 2;
        opt = s == 2 ? JPEG_SCALE_HALF : s == 4 ? JPEG_SCALE_QUARTER : s == 8 ? JPEG_SCALE_EIGHTH : 0;
      }
      srcOrigMax = max(w, h);
      jpg->setPixelType(RGB565_LITTLE_ENDIAN);
      if (!allocSrc((w + s - 1) / s, (h + s - 1) / s)) why = "JPEG too large";
      else ok = jpg->decode(0, 0, opt) == 1;
      if (!ok && rgba) why = "JPEG decode error";
      jpg->close();
    } else why = "bad JPEG";
    delete jpg;
    return ok;
  }
  if (len > 6 && !memcmp(data, "\0\0\1\0", 4)) return decodeIco(data, len, why);
  if (len > 4 && !memcmp(data, "GIF8", 4)) why = "GIF not supported";
  else if (len > 12 && !memcmp(data + 8, "WEBP", 4)) why = "WebP not supported";
  else if (len > 5 && (memmem(data, min(len, (size_t)256), "<svg", 4) || memmem(data, min(len, (size_t)256), "<?xml", 5))) why = "SVG not supported";
  return false;
}

// Fit the decoded source into bw x bh (aspect kept), area average, alpha weighted.
static void fit(int bw, int bh, uint16_t* rgb, uint8_t* al, int& dw, int& dh) {
  const float s = fminf((float)bw / srcW, (float)bh / srcH);
  dw = max(1, min(bw, (int)lroundf(srcW * s)));
  dh = max(1, min(bh, (int)lroundf(srcH * s)));
  if (s > 1.0f) {                                     // enlarging (big size from a small favicon): bilinear, alpha weighted
    for (int y = 0; y < dh; y++) {
      if ((y & 7) == 7) vTaskDelay(1);
      const float fy = fmaxf(0.f, (y + 0.5f) * srcH / dh - 0.5f);
      const int y0 = min((int)fy, srcH - 1), y1 = min(y0 + 1, srcH - 1);
      const float wy = fy - y0;
      for (int x = 0; x < dw; x++) {
        const float fx = fmaxf(0.f, (x + 0.5f) * srcW / dw - 0.5f);
        const int x0 = min((int)fx, srcW - 1), x1 = min(x0 + 1, srcW - 1);
        const float wx = fx - x0;
        const uint32_t c[4] = { rgba[(size_t)y0 * srcW + x0], rgba[(size_t)y0 * srcW + x1], rgba[(size_t)y1 * srcW + x0], rgba[(size_t)y1 * srcW + x1] };
        const float w[4] = { (1 - wx) * (1 - wy), wx * (1 - wy), (1 - wx) * wy, wx * wy };
        float sa = 0, sr = 0, sg = 0, sb = 0;
        for (int k = 0; k < 4; k++) {
          const float a = (c[k] >> 24) * w[k];
          sa += a; sr += (c[k] & 0xFF) * a; sg += ((c[k] >> 8) & 0xFF) * a; sb += ((c[k] >> 16) & 0xFF) * a;
        }
        const int i = y * dw + x;
        al[i] = (uint8_t)lroundf(sa);
        if (sa > 0.01f) {
          const uint32_t r = min(255, (int)(sr / sa)), g = min(255, (int)(sg / sa)), b = min(255, (int)(sb / sa));
          rgb[i] = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
        } else rgb[i] = 0;
      }
    }
    return;
  }
  for (int y = 0; y < dh; y++) {
    if ((y & 7) == 7) vTaskDelay(1);                  // let the display and WiFi tasks in
    const int y0 = y * srcH / dh, y1 = max(y0 + 1, (y + 1) * srcH / dh);
    for (int x = 0; x < dw; x++) {
      const int x0 = x * srcW / dw, x1 = max(x0 + 1, (x + 1) * srcW / dw);
      uint32_t sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
      for (int yy = y0; yy < y1; yy++) {
        const uint32_t* row = rgba + (size_t)yy * srcW;
        for (int xx = x0; xx < x1; xx++) {
          const uint32_t c = row[xx], a = c >> 24;
          sa += a; sr += (c & 0xFF) * a; sg += ((c >> 8) & 0xFF) * a; sb += ((c >> 16) & 0xFF) * a; n++;
        }
      }
      const int i = y * dw + x;
      al[i] = (uint8_t)(sa / n);
      if (sa) {
        const uint32_t r = sr / sa, g = sg / sa, b = sb / sa;
        rgb[i] = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
      } else rgb[i] = 0;
    }
  }
}

static bool writeLgo(const String& path, int bw, int bh, uint32_t tag) {
  static uint16_t* rgb = nullptr;
  static uint8_t* al = nullptr;
  if (!rgb) rgb = (uint16_t*)heap_caps_malloc(WRITE_PX * 2, MALLOC_CAP_SPIRAM);
  if (!al) al = (uint8_t*)heap_caps_malloc(WRITE_PX, MALLOC_CAP_SPIRAM);
  if (!rgb || !al) return false;
  int dw, dh;
  fit(bw, bh, rgb, al, dw, dh);
  if (!sdStoreReady()) return false;
  SdTime g("write logo");
  File f = SD.open(path + ".tmp", "w");
  if (!f) return false;
  LgoHead hd = { { 'L', 'G', 'O', '1' }, (uint16_t)dw, (uint16_t)dh, tag };
  const size_t n = (size_t)dw * dh;
  bool ok = f.write((uint8_t*)&hd, sizeof hd) == sizeof hd && f.write((uint8_t*)rgb, n * 2) == n * 2 && f.write(al, n) == n;
  f.close();
  SD.remove(path);
  ok = ok && SD.rename(path + ".tmp", path);
  if (!ok) SD.remove(path + ".tmp");
  return ok;
}

// ---------------------------------------------------------------- network
static String urlEncode(const char* s) {
  String o;
  for (; *s; s++) {
    const uint8_t c = *s;
    if (isalnum(c) || strchr("-_.~", c)) o += (char)c;
    else { char b[4]; snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o;
}

// GET into dl. 0 = failed. netErr: the server could not be reached (don't remember "no logo" then).
static size_t fetch(const String& url, bool& netErr) {
  dlLen = 0;
  netErr = false;
  NetworkClientSecure tls;
  NetworkClient plain;
  HTTPClient http;
  tls.setInsecure();                                  // public pictures
  const bool https = url.startsWith("https://");
  if (!(https ? http.begin(tls, url) : http.begin(plain, url))) return 0;
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("yoRadio-S31/1.0");
  http.setConnectTimeout(6000);
  http.setTimeout(6000);
  const int code = http.GET();
  if (code == 200) {
    const int size = http.getSize();
    NetworkClient* s = http.getStreamPtr();
    uint32_t last = millis();
    while (dlLen < DL_CAP && (size < 0 || dlLen < (size_t)size) && millis() - last < 6000) {
      int n = s->available();
      if (n > 0) {
        n = s->read(dl + dlLen, min((size_t)n, DL_CAP - dlLen));
        if (n > 0) { dlLen += n; last = millis(); }
      } else if (!s->connected()) break;
      else vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (size > 0 && dlLen != (size_t)size) dlLen = 0;
  } else {
    netErr = code < 0;                                 // connection failed / timeout
    log_w("[LOGO] http %d: %s", code, url.c_str());
  }
  http.end();
  return dlLen;
}

// radio-browser JSON answer in dl: the stations' names and favicons, in order.
static String jsonValue(size_t& p, const char* key, size_t end) {   // next "key":"value" from p (p moves past it)
  const size_t kl = strlen(key);
  for (; p + kl < end; p++) {
    if (dl[p] != '"' || memcmp(dl + p + 1, key, kl) || dl[p + 1 + kl] != '"') continue;
    size_t q = p + kl + 2;
    while (q < end && (dl[q] == ' ' || dl[q] == ':')) q++;
    if (q >= end || dl[q] != '"') continue;
    String v;
    for (q++; q < end && dl[q] != '"'; q++) {
      if (dl[q] == '\\' && q + 1 < end) q++;        // \/ -> /
      v += (char)dl[q];
    }
    p = q;
    return v;
  }
  p = end;
  return "";
}

// Accented Latin letters -> plain ones, like radio-browser's search ("Klubrádió" = "Klubradio", "Petőfi" = "Petofi")
static char foldLatin(uint32_t cp) {
  static const char L1[] = "AAAAAAACEEEEIIIIDNOOOOO_OUUUUYTsaaaaaaaceeeeiiiidnooooo_ouuuuyty";      // U+00C0..U+00FF
  static const char EA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";      // U+0100..U+017F
  if (cp >= 0xC0 && cp <= 0xFF) return L1[cp - 0xC0] == '_' ? 0 : L1[cp - 0xC0];
  if (cp >= 0x100 && cp <= 0x17F) return EA[cp - 0x100];
  return 0;
}
static String norm(const String& s) {                 // lower case, letters/digits, single spaces ("The Big 80's" -> "the big 80s")
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = tolower((uint8_t)s[i]);
    const uint8_t b0 = (uint8_t)s[i];
    if (b0 >= 0xC3 && b0 <= 0xC5 && i + 1 < s.length() && ((uint8_t)s[i + 1] & 0xC0) == 0x80) {   // 2-byte UTF-8, Latin
      const char f = foldLatin(((b0 & 0x1F) << 6) | ((uint8_t)s[i + 1] & 0x3F));
      if (f) { i++; o += (char)tolower((uint8_t)f); continue; }
    }
    if (isalnum((uint8_t)c) || (uint8_t)c >= 0x80) o += c;
    else if (c == ' ' || c == '-' || c == '_' || c == '.' || c == '|' || c == '/') { if (o.length() && o[o.length() - 1] != ' ') o += ' '; }
  }
  o.trim();
  return o;
}

// 0 = PNG/JPEG or unknown, 1 = probably a format we can't read (still tried last), 2 = never (placeholder pictures)
static int favRank(String f) {
  f.toLowerCase();
  if (!f.startsWith("http") || f.indexOf("ui-avatars.com") >= 0) return 2;
  const int q = f.indexOf('?');
  if (q > 0) f = f.substring(0, q);
  return f.endsWith(".gif") || f.endsWith(".svg") || f.endsWith(".webp") ? 1 : 0;
}

// Best favicon among the stations in the answer. mode 0: any station (matched by URL), 1: same name,
// 2: name starts with ours as whole words ("Brian FM" -> "Brian FM 105.6 Nelson", not "LM Radio" -> "Calm Radio").
// Country of the stream from its host name ("icast.connectmedia.hu" -> "HU"), "" when the ending says nothing.
static String streamCountry(const char* url) {
  String h = url ? url : "";
  int a = h.indexOf("://"); if (a >= 0) h = h.substring(a + 3);
  int e = h.length();
  for (const char* sep : { "/", ":", "?" }) { const int k = h.indexOf(sep); if (k >= 0 && k < e) e = k; }
  h = h.substring(0, e);
  const int dot = h.lastIndexOf('.');
  if (dot < 0) return "";
  String t = h.substring(dot + 1);
  t.toLowerCase();
  if (t.length() != 2 || isdigit((uint8_t)t[0])) return "";            // .com .net ..., or an IP address
  static const char* const VANITY[] = { "fm", "tv", "io", "co", "me", "ly", "am", "to", "cc", "ws", "ai", "gg", "eu", "nu", "la", "fi" };
  for (const char* v : VANITY) if (t == v) return "";                 // used by stations everywhere (.fi: radio-browser's own hosts)
  if (t == "uk") return "GB";
  t.toUpperCase();
  return t;
}
static String s_streamCC;                             // set by lookup() for pickFavicon()

static String pickFavicon(const char* ours, int mode) {
  const String n = norm(ours);
  String best;
  int bestRank = 2;
  size_t p = 0;
  while (p < dlLen) {
    const String name = jsonValue(p, "name", dlLen);
    if (p >= dlLen) break;
    size_t q = p;
    const String fav = jsonValue(q, "favicon", dlLen);
    p = q;
    size_t q2 = p;
    const String cc = jsonValue(q2, "countrycode", dlLen);   // comes after "favicon" in each station
    if (q2 < dlLen) p = q2;
    const String c = norm(name);
    bool ok = mode == 0 || c == n;
    if (!ok && mode == 2) ok = c.startsWith(n) && c.length() > n.length() && c[n.length()] == ' ';
    if (ok && mode != 0 && s_streamCC.length() && cc.length() && !cc.equalsIgnoreCase(s_streamCC)) ok = false;   // a namesake abroad
    const int r = favRank(fav);
    if (ok && r < bestRank) { best = fav; bestRank = r; if (r == 0) break; }
  }
  return best;
}

// Ask radio-browser. answered: an answer came (no logo if the result is empty).
static String lookup(const char* name, const char* url, bool& answered) {
  answered = false;
  s_streamCC = streamCountry(url);
  for (const char* host : HOSTS) {
    bool netErr = false;
    const String base = String("https://") + host + "/json/stations/";
    const String q = "?hidebroken=true&order=votes&reverse=true&limit=20";
    if (url && *url && fetch(base + "byurl?url=" + urlEncode(url), netErr)) {
      answered = true;
      String f = pickFavicon(name, 0);
      if (f.length()) return f;
    } else if (netErr) continue;                      // try the next server
    if (fetch(base + "byname/" + urlEncode(name) + q, netErr)) {   // case-insensitive "contains": checked by pickFavicon
      answered = true;
      String f = pickFavicon(name, 1);
      if (f.isEmpty()) f = pickFavicon(name, 2);
      return f;
    }
    if (!netErr) { answered = true; return ""; }
  }
  return "";
}

// ---------------------------------------------------------------- the work
static bool readSdFile(const String& path) {
  if (!sdStoreReady()) return false;
  SdTime g("read picture");
  File f = SD.open(path, "r");
  if (!f) return false;
  dlLen = min((size_t)f.size(), DL_CAP);
  dlLen = f.read(dl, dlLen);
  f.close();
  return dlLen > 0;
}

// Make sure the cache has this station's logo in the given sizes. Returns true if it is there.
// head: also the size for the player screen's header (else only the list size: background pass).
static bool ensure(const char* name, const char* url, bool head) {
  size_t ovSize = 0;
  const String ov = overridePath(name, ovSize);
  const String listP = cachePath(name, LOGO_LIST_W, LOGO_LIST_H);
  const String mainP = head ? cachePath(name, LOGO_HEAD_W, LOGO_HEAD_H) : listP;
  const String bigP = cachePath(name, LOGO_BIG_W, LOGO_BIG_H);
  if (!sdStoreReady()) return false;
  // up to date?
  {
    SdTime g("check logo");
    File f = SD.open(mainP, "r");
    if (f) {
      LgoHead hd;
      bool ok = f.read((uint8_t*)&hd, sizeof hd) == sizeof hd && !memcmp(hd.magic, "LGO1", 4) && hd.tag == (uint32_t)ovSize;
      f.close();
      if (ok && SD.exists(listP) && (!head || SD.exists(bigP))) return true;   // (SdTime still checks this; logos from before the big size: made once more)
    }
  }
  const char* why = "";
  bool ok = false;
  if (ov.length()) {
    ok = readSdFile(ov) && decodeAny(dl, dlLen, why);
    log_i("[LOGO] '%s': own picture %s%s%s", name, ov.c_str(), ok ? "" : ": ", ok ? "" : why);
  } else {
    if (noteFresh(name)) return false;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 35000) return false;   // TLS: try again later
    bool answered = false;
    const String fav = lookup(name, url, answered);
    if (!answered) { log_w("[LOGO] '%s': radio-browser not reachable", name); return false; }
    bool netErr = false;
    if (fav.isEmpty()) why = "radio-browser has none";
    else if (!fetch(fav, netErr)) why = "download failed";
    else ok = decodeAny(dl, dlLen, why);
    if (ok && srcOrigMax < MIN_SRC) { ok = false; why = "too small"; }
    log_i("[LOGO] '%s': %s %s", name, fav.c_str(), ok ? "ok" : why);
    if (!ok && !netErr && sdStoreReady()) { SdTime g("write note"); File f = SD.open(missPath(name), "w"); if (f) { f.print(fav); f.print('\n'); f.print(why); f.print('\n'); f.print((long)time(nullptr)); f.close(); } }
    if (!ok) { char m[76]; snprintf(m, sizeof m, "logo %.30s: %s", name, why); healthEvent(m); }
  }
  if (ok) {
    ok = writeLgo(listP, LOGO_LIST_W, LOGO_LIST_H, ovSize);
    if (ok && head) ok = writeLgo(mainP, LOGO_HEAD_W, LOGO_HEAD_H, ovSize);
    if (ok && head && !writeLgo(bigP, LOGO_BIG_W, LOGO_BIG_H, ovSize)) log_w("[LOGO] '%s': big size not written", name);   // optional
  }
  free(rgba);
  rgba = nullptr;
  listLoad(name);                                     // the station list's RAM copy (or "none")
  return ok;
}

static void requestRedraw() { display.putRequest(LOGOART, 0); }

static void showFor(const char* name) {
  const int next = shownSlot == 0 ? 1 : 0;           // never write the slot on screen
  if (*name && readLgo(cachePath(name, LOGO_HEAD_W, LOGO_HEAD_H), LOGO_HEAD_W, LOGO_HEAD_H, slot[next].rgb, slot[next].a, slot[next].img)) {
    slot[next].big.w = 0;                             // full-screen cover size, if there is one
    if (slot[next].bigRgb && slot[next].bigA)
      readLgo(cachePath(name, LOGO_BIG_W, LOGO_BIG_H), LOGO_BIG_W, LOGO_BIG_H, slot[next].bigRgb, slot[next].bigA, slot[next].big);
    logoGen++;
    shownSlot = next;
    char m[64]; snprintf(m, sizeof m, "badge logo %ux%u slot %d", slot[next].img.w, slot[next].img.h, next); healthEvent(m);
  } else {
    healthEvent(*name ? "badge logo: none in cache" : "badge logo: off");
    if (shownSlot < 0) return;
    shownSlot = -1;
  }
  requestRedraw();
}

// Background pass over the playlist: one station that has no logo yet (and no "none" note) per call.
static uint8_t* pl = nullptr;
static size_t plLen = 0, plPos = 0;
static bool plDone = false;
static void prefetchRestart() { free(pl); pl = nullptr; plLen = plPos = 0; plDone = false; }
static bool prefetchStep() {
  bool& done = plDone;
  if (done) return false;
  if (!pl) {
    File f = config.SDPLFS()->open(REAL_PLAYL, "r");
    if (!f) { done = true; return false; }
    plLen = f.size();
    pl = (uint8_t*)heap_caps_malloc(plLen + 1, MALLOC_CAP_SPIRAM);
    if (!pl) { f.close(); done = true; return false; }
    plLen = f.read(pl, plLen);
    f.close();
    pl[plLen] = 0;
  }
  while (plPos < plLen) {
    char line[BUFLEN * 2 + 16];
    size_t n = 0;
    while (plPos < plLen && pl[plPos] != '\n' && n < sizeof line - 1) line[n++] = pl[plPos++];
    while (plPos < plLen && pl[plPos] != '\n') plPos++;
    plPos++;
    line[n] = 0;
    char name[BUFLEN] = "", url[BUFLEN] = "";
    int ovol = 0;
    if (!config.parseCSV(line, name, url, ovol) || !*name) continue;
    if (!sdStoreReady()) return false;
    if (sdExists(cachePath(name, LOGO_LIST_W, LOGO_LIST_H))) continue;
    size_t sz;
    if (noteFresh(name) && overridePath(name, sz).isEmpty()) continue;
    if (ensure(name, url, 0)) requestRedraw();       // the station list shows it
    return true;
  }
  free(pl);
  pl = nullptr;
  done = true;
  log_i("[LOGO] background pass done");
  return false;
}

static volatile bool upOk = false;

// Jobs from the web page (playlist editor): redo one station now. forget: delete its pictures first.
struct Job { String name, url; bool forget; };
static std::vector<Job> jobs;
static void addJob(const String& name, const String& url, bool forget) {
  if (!mtx || name.isEmpty()) return;
  xSemaphoreTake(mtx, portMAX_DELAY);
  if (jobs.size() < 16) jobs.push_back({ name, url, forget });
  xSemaphoreGive(mtx);
  if (task) xTaskNotifyGive(task);
}
void stationLogoForget(const char* name, const char* url) { addJob(name ? name : "", url ? url : "", true); }

static void forgetFiles(const char* name) {           // the user's picture, the cache files, the "none" note
  if (!sdStoreReady()) return;
  SdTime g("forget");
  size_t sz;
  for (String ov = overridePath(name, sz); ov.length(); ov = overridePath(name, sz)) if (!SD.remove(ov)) break;
  char pre[12]; snprintf(pre, sizeof pre, "%08lx", (unsigned long)fnv(name));
  File d = SD.open(CACHE);
  std::vector<String> del;
  if (d) {
    for (File f = d.openNextFile(); f; f = d.openNextFile()) { if (!strncmp(f.name(), pre, 8)) del.push_back(String(CACHE) + "/" + f.name()); f.close(); }
    d.close();
  }
  for (auto& p : del) SD.remove(p);
}

// GET /logo?name=<station>: the cached picture (player screen size, else list size) as an .lgo file
bool stationLogoFile(const char* name, uint8_t* buf, size_t cap, size_t& len) {
  len = 0;
  if (!sdStoreReady() || !name || !*name) return false;
  SdTime g("web logo");
  for (String p : { cachePath(name, LOGO_HEAD_W, LOGO_HEAD_H), cachePath(name, LOGO_LIST_W, LOGO_LIST_H) }) {
    File f = SD.open(p, "r");
    if (!f) continue;
    len = f.read(buf, min((size_t)f.size(), cap));
    f.close();
    if (len > sizeof(LgoHead)) return true;
  }
  return false;
}

// POST /uploadlogo?name=<station> with a .png/.jpg file: saved as /logos/<station>.<ext> (async_tcp task)
void stationLogoUpload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final) {
  static File f;
  static String path;
  if (!index) {
    upOk = false;
    path = "";
    String ext = filename.substring(filename.lastIndexOf('.'));
    ext.toLowerCase();
    const String n = req->hasParam("name") ? fileName(req->getParam("name")->value().c_str()) : "";
    if (!sdStoreReady() || n.isEmpty() || (ext != ".png" && ext != ".jpg" && ext != ".jpeg")) return;
    if (!SD.exists(DIR)) SD.mkdir(DIR);
    for (const char* e : { ".png", ".jpg", ".jpeg", ".PNG", ".JPG" }) SD.remove(String(DIR) + "/" + n + e);   // only one picture per station
    path = String(DIR) + "/" + n + ext;
    f = SD.open(path, "w");
  }
  if (f && len) f.write(data, len);
  if (final && f) {
    f.close();
    upOk = true;
    healthEvent(("logo uploaded: " + path).c_str());
    addJob(req->getParam("name")->value(), "", false);
  }
}
bool stationLogoUploadOk() { return upOk; }

static volatile bool clearReq = false;
void stationLogoClear() { clearReq = true; if (task) xTaskNotifyGive(task); }

static void clearCache() {                            // all downloaded logos and "none" notes (own pictures stay)
  listForgetAll();
  SdTime g("clear");
  File d = SD.open(CACHE);
  int n = 0;
  if (d) {
    std::vector<String> names;
    for (File f = d.openNextFile(); f; f = d.openNextFile()) { if (!f.isDirectory()) names.push_back(String(CACHE) + "/" + f.name()); f.close(); }
    d.close();
    for (auto& p : names) if (SD.remove(p)) n++;
  }
  char m[40]; snprintf(m, sizeof m, "logo cache cleared: %d files", n); healthEvent(m);
}

// Background pass only while the stream is comfortably buffered and nobody is zapping through stations.
static uint32_t lastChange = 0;
static bool quiet() {
  if (millis() - lastChange < QUIET_MS) return false;
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 45000) return false;
  if (!player.isRunning()) return true;
  const uint32_t size = player.getInBufferSize();
  return size && player.inBufferFilled() > size / 2;
}

static void logoTask(void*) {
  String have = "\x01";                               // station whose logo is on screen (or tried)
  vTaskDelay(pdMS_TO_TICKS(8000));                    // let the stream and the cover lookup start first
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(PREFETCH_GAP_MS));
    if (!sdStoreReady()) continue;
    if (clearReq) {
      clearReq = false;
      clearCache();
      prefetchRestart();
      have = "\x01";                                  // load the playing station's logo again
      shownSlot = -1;
      requestRedraw();
    }
    for (;;) {                                        // jobs from the web page
      Job j;
      xSemaphoreTake(mtx, portMAX_DELAY);
      const bool any = !jobs.empty();
      if (any) { j = jobs.front(); jobs.erase(jobs.begin()); }
      xSemaphoreGive(mtx);
      if (!any) break;
      if (j.forget) forgetFiles(j.name.c_str());
      healthEvent(((j.forget ? "logo redo: " : "logo own picture: ") + j.name).c_str());
      ensure(j.name.c_str(), j.url.c_str(), true);
      if (j.name == have) have = "\x01";              // on screen: load it again
      requestRedraw();                                // station list
    }
    {                                                 // station list rows the display asked for
      bool got = false;
      for (;;) {
        String n;
        xSemaphoreTake(mtx, portMAX_DELAY);
        if (!listWant.empty()) { n = listWant.front(); listWant.erase(listWant.begin()); listWantKey.erase(listWantKey.begin()); }
        xSemaphoreGive(mtx);
        if (n.isEmpty() || !sdStoreReady()) break;
        if (listLoad(n)) got = true;
        vTaskDelay(1);
      }
      if (got) requestRedraw();
      if (!sdStoreReady()) continue;
    }
    char name[BUFLEN], url[BUFLEN];
    xSemaphoreTake(mtx, portMAX_DELAY);
    strlcpy(name, wantName, sizeof name);
    strlcpy(url, wantUrl, sizeof url);
    xSemaphoreGive(mtx);
    if (have != name) {
      have = name;
      lastChange = millis();
      if (*name) {
        healthEvent((String("logo: ") + name).c_str());
        ensure(name, url, true);
      }
      showFor(name);
      continue;
    }
    static uint32_t lastPrefetch = 0;                 // woken often (list rows, jobs): keep the 15 s gap
    static uint32_t passStart = millis();             // go over the playlist again every 6 hours (notes expire)
    if (plDone && millis() - passStart > 6UL * 3600 * 1000) { prefetchRestart(); passStart = millis(); }
    if (quiet() && millis() - lastPrefetch >= PREFETCH_GAP_MS) { lastPrefetch = millis(); prefetchStep(); }
  }
}

static void setWanted(bool playing) {
  if (!mtx) return;
  xSemaphoreTake(mtx, portMAX_DELAY);
  strlcpy(wantName, playing ? config.station.name : "", sizeof wantName);
  strlcpy(wantUrl, playing ? config.station.url : "", sizeof wantUrl);
  xSemaphoreGive(mtx);
  if (task) xTaskNotifyGive(task);
}

class StationLogoPlugin : public Plugin {
 public:
  void on_setup() override {
    dl = (uint8_t*)heap_caps_malloc(DL_CAP, MALLOC_CAP_SPIRAM);
    for (auto& s : slot) {
      s.rgb = (uint16_t*)heap_caps_malloc(MAIN_MAX * MAIN_MAX * 2, MALLOC_CAP_SPIRAM);
      s.a = (uint8_t*)heap_caps_malloc(MAIN_MAX * MAIN_MAX, MALLOC_CAP_SPIRAM);
      s.bigRgb = (uint16_t*)heap_caps_malloc(LOGO_BIG_W * LOGO_BIG_H * 2, MALLOC_CAP_SPIRAM);
      s.bigA = (uint8_t*)heap_caps_malloc(LOGO_BIG_W * LOGO_BIG_H, MALLOC_CAP_SPIRAM);
    }
    mtx = xSemaphoreCreateMutex();
    if (!dl || !slot[0].rgb || !slot[1].a || !mtx) { log_e("[LOGO] disabled: no memory"); return; }
    // core 0, below the display: core 1 has the stream reader (loopTask) and the decoder; sharing it starved the stream
    xTaskCreatePinnedToCore(logoTask, "stlogo", 12288, nullptr, 1, &task, 0);
  }
  void on_end_setup() override {
    if (sdStoreReady() && !SD.exists(CACHE)) { SD.mkdir(DIR); SD.mkdir(CACHE); }
  }
  void on_station_change() override { setWanted(true); }
  void on_start_play() override { setWanted(true); }
  void on_stop_play() override { setWanted(false); }
};
static StationLogoPlugin plugin;
void stationLogoPluginInit() { pm.add(&plugin); }

#elif DSP_MODEL==DSP_RGB800
const LogoImg* stationLogoMain() { return nullptr; }
uint32_t stationLogoKey() { return 0; }
bool stationLogoList(const char*, uint8_t*, LogoImg&) { return false; }
void stationLogoClear() {}
void stationLogoUpload(AsyncWebServerRequest*, const String&, size_t, uint8_t*, size_t, bool) {}
void stationLogoForget(const char*, const char*) {}
bool stationLogoFile(const char*, uint8_t*, size_t, size_t& len) { len = 0; return false; }
bool stationLogoUploadOk() { return false; }
void stationLogoPluginInit() {}
#endif
