#include "albumart.h"
#ifdef ALBUM_ART
#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <esp_heap_caps.h>
#include "driver/jpeg_decode.h"
#include "../../pluginsManager/pluginsManager.h"
#include "../../core/config.h"
#include "../../core/display.h"
#include "../../core/player.h"
#include "../../displays/modernui.h"
#include "match.h"
#include "../../core/health.h"

static constexpr int    MAX_PX  = 160;
static constexpr size_t IN_SIZE = 384 * 1024;              // 480x480 covers are 60-120 KB
static uint8_t* inBuf = nullptr;                          // search result, then the JPEG
static size_t   inCap = 0;
static uint8_t* out[2] = { nullptr, nullptr };            // decoded covers: one shown, one being written
static size_t   outCap = 0;
static int      outPx[2] = { 0, 0 };
static uint8_t* big[2] = { nullptr, nullptr };            // the same covers in 480x480, loaded on demand
static size_t   bigCap = 0;
static volatile bool bigOk[2] = { false, false };
static volatile bool bigOpen = false;
static volatile uint32_t gen[2] = { 0, 0 };
static jpeg_decoder_handle_t jpeg = nullptr;
static TaskHandle_t task = nullptr;
static SemaphoreHandle_t mtx = nullptr;
static char     wanted[256] = "";                         // current title, "" = show nothing
static volatile int shown = 0;                            // 0 = none, else buffer number + 1 (display task)

CoverBox albumArtBox() {
  if (config.store.vuLayout == 0) return { 672, 268, 112 };   // Default: where the weather icon is (right)
  if (modernUI()) return { 44, 189, 112 };                     // modern look: left of the clock frame
  return { 42, 184, 160 };                                    // BoomBox etc.: left of the clock
}

void albumArtSet(int n) { shown = n; }
const uint16_t* albumArtPixels(int px) {
  return shown && outPx[shown - 1] == px ? (const uint16_t*)out[shown - 1] : nullptr;
}

const uint16_t* albumArtBigPixels() { int n = shown; return n && bigOk[n - 1] ? (const uint16_t*)big[n - 1] : nullptr; }
uint32_t albumArtKey() { int n = shown; return n ? gen[n - 1] * 2 + bigOk[n - 1] : 0; }
bool albumArtHit(uint16_t x, uint16_t y) {
  CoverBox b = albumArtBox();
  return albumArtPixels(b.px) && x >= b.x && x < b.x + b.px && y >= b.y && y < b.y + b.px;
}
void albumArtBig(bool open) {
  bigOpen = open;
  if (open && task) xTaskNotifyGive(task);
}

static void setWanted(const char* t) {
  if (!task) return;
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool same = !strcmp(wanted, t);
  strlcpy(wanted, t, sizeof wanted);
  xSemaphoreGive(mtx);
  if (!same || *t) xTaskNotifyGive(task);
}

void albumArtRefresh() {
  setWanted(!config.store.albumArtOff && player.isRunning() ? config.station.title : "");
}

static void show(int n) {                                 // repeat: requests are dropped while the UI is rebuilt
  for (int i = 0; i < 20 && shown != n; i++) {
    display.putRequest(COVERART, n);
    vTaskDelay(pdMS_TO_TICKS(250));
  }
}

static size_t fetch(const std::string& url) {
  size_t len = 0;
  NetworkClientSecure tls;
  NetworkClient plain;
  HTTPClient http;
  tls.setInsecure();                                      // public data; only used to pick a picture
  bool ok = url.compare(0, 8, "https://") == 0 ? http.begin(tls, url.c_str()) : http.begin(plain, url.c_str());
  if (!ok) return 0;
  http.useHTTP10(true);                                   // no chunked encoding
  http.setConnectTimeout(6000);
  http.setTimeout(6000);
  int code = http.GET();
  if (code == 200) {
    int size = http.getSize();                            // -1 = until the server closes
    NetworkClient* s = http.getStreamPtr();
    uint32_t last = millis();
    while (len < inCap && (size < 0 || len < (size_t)size) && millis() - last < 6000) {
      int n = s->available();
      if (n > 0) {
        n = s->read(inBuf + len, min((size_t)n, inCap - len));
        if (n > 0) { len += n; last = millis(); }
      } else if (!s->connected()) break;
      else vTaskDelay(pdMS_TO_TICKS(5));
    }
    if (size > 0 && len != (size_t)size) len = 0;         // cut off
  } else log_w("[ART] http %d", code);
  http.end();
  return len;
}

static bool decode(size_t len, uint8_t* dst, size_t cap, int px) {
  jpeg_decode_picture_info_t info = {};
  esp_err_t r = jpeg_decoder_get_info(inBuf, len, &info);
  if (r != ESP_OK || info.width != px || info.height != px) {
    log_w("[ART] unusable picture: %u bytes, %s, %ux%u", (unsigned)len, esp_err_to_name(r), (unsigned)info.width, (unsigned)info.height);
    return false;
  }
  jpeg_decode_cfg_t cfg = {};
  cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
  cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;         // = little endian, like the frame buffer
  cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  uint32_t got = 0, t = micros();
  esp_err_t e = jpeg_decoder_process(jpeg, &cfg, inBuf, len, dst, cap, &got);
  log_i("[ART] hardware decode %ux%u: %s, %lu us", (unsigned)info.width, (unsigned)info.height, esp_err_to_name(e), micros() - t);
  return e == ESP_OK;
}

// Large version of the cover in buffer b. url: the small one.
static void fetchBig(int b, std::string url, int px, bool& tried) {
  if (!bigOpen || bigOk[b] || tried || !big[b]) return;
  std::string a = std::to_string(px), n = std::to_string(ALBUM_ART_BIG);
  a += "x" + a;
  size_t p = url.rfind(a);
  if (p == std::string::npos) return;
  url.replace(p, a.size(), n + "x" + n);
  size_t len = fetch(url);
  if (!len) { log_w("[ART] large cover: download failed"); return; }
  tried = true;                                           // don't repeat a picture that can't be decoded
  if (decode(len, big[b], bigCap, ALBUM_ART_BIG)) bigOk[b] = true;
}

static void artTask(void*) {
  std::string miss;                                       // last song without a cover: don't ask again
  std::string have;                                       // song whose cover is in buffer `cur`
  std::string haveUrl;
  bool bigTried = false;
  uint32_t count = 0;
  int cur = 0, havePx = 0;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    xSemaphoreTake(mtx, portMAX_DELAY);
    bool same = !have.empty() && have == wanted;
    xSemaphoreGive(mtx);
    if (bigOpen && same && shown == cur + 1 && havePx == albumArtBox().px) {   // cover was tapped: no need to wait
      fetchBig(cur, haveUrl, havePx, bigTried);
      continue;
    }
    while (true) {                                        // titles arrive in bursts, and a new station needs a moment
      xSemaphoreTake(mtx, portMAX_DELAY);
      bool none = !wanted[0];
      xSemaphoreGive(mtx);
      if (none || !ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2500))) break;
    }
    xSemaphoreTake(mtx, portMAX_DELAY);
    std::string t = wanted;
    xSemaphoreGive(mtx);
    std::string artist, title;
    int px = albumArtBox().px;
    if (t == miss || !albumart::split(t, artist, title)) { show(0); continue; }
    if (t == have && px == havePx) { show(cur + 1); fetchBig(cur, haveUrl, havePx, bigTried); continue; }
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < 35000) {   // TLS buffers live in PSRAM (s31_sdkconfig.txt)
      log_w("[ART] skipped, only %u bytes of internal memory free", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
      show(0);
      continue;
    }
    healthEvent(("cover lookup: " + t).c_str());
    std::string url;
    size_t len = fetch(albumart::searchUrl(artist, title));
    if (!len) log_w("[ART] search failed");
    if (len) {
      url = albumart::pick(std::string((char*)inBuf, len), artist, title, px);
      if (url.empty()) miss = t;
    }
    int next = shown ? 2 - shown : 0;                     // never write the buffer on screen
    if (next == cur) have.clear();
    bool ok = url.length() && (len = fetch(url));
    if (ok) {
      bigOk[next] = false;
      ok = decode(len, out[next], outCap, px);
      if (ok) { outPx[next] = px; gen[next] = ++count; }
    }
    log_i("[ART] '%s' / '%s': %s", artist.c_str(), title.c_str(), ok ? "cover shown" : url.length() ? "download or decode failed" : "no cover found");
    healthEvent(ok ? "cover done" : "cover: none");
    if (ok) { cur = next; have = t; havePx = px; haveUrl = url; bigTried = false; }
    xSemaphoreTake(mtx, portMAX_DELAY);
    bool changed = t != wanted;
    xSemaphoreGive(mtx);
    if (!changed) {                                       // else: the next notification is already waiting
      show(ok ? cur + 1 : 0);
      if (ok) fetchBig(cur, haveUrl, havePx, bigTried);
    }
  }
}

class AlbumArtPlugin : public Plugin {
  public:
    void on_setup() override {
      size_t c2 = 0;
      jpeg_decode_memory_alloc_cfg_t in = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER };
      jpeg_decode_memory_alloc_cfg_t o = { .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER };
      jpeg_decode_engine_cfg_t eng = {};
      eng.timeout_ms = 200;
      inBuf = (uint8_t*)jpeg_alloc_decoder_mem(IN_SIZE, &in, &inCap);
      out[0] = (uint8_t*)jpeg_alloc_decoder_mem(MAX_PX * MAX_PX * 2, &o, &outCap);
      out[1] = (uint8_t*)jpeg_alloc_decoder_mem(MAX_PX * MAX_PX * 2, &o, &c2);
      big[0] = (uint8_t*)jpeg_alloc_decoder_mem(ALBUM_ART_BIG * ALBUM_ART_BIG * 2, &o, &bigCap);
      big[1] = (uint8_t*)jpeg_alloc_decoder_mem(ALBUM_ART_BIG * ALBUM_ART_BIG * 2, &o, &bigCap);
      mtx = xSemaphoreCreateMutex();
      esp_err_t e = jpeg_new_decoder_engine(&eng, &jpeg);
      if (!inBuf || !out[0] || !out[1] || e != ESP_OK) { log_e("[ART] disabled: %s", esp_err_to_name(e)); return; }
      xTaskCreatePinnedToCore(artTask, "albumart", 10240, nullptr, 1, &task, 0);   // core 0: keep core 1 for the stream reader + decoder
    }
    void on_track_change() override { setWanted(config.store.albumArtOff ? "" : config.station.title); }
    void on_stop_play() override { setWanted(""); }
};
static AlbumArtPlugin plugin;
void albumArtPluginInit() { pm.add(&plugin); }
#endif
