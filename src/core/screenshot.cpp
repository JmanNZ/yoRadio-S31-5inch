// yoRadio-S31: screenshots over a plain socket (port 8081), because AsyncWebServer sends big replies at ~15 KB/s.
// curl http://<radio>:8081/ -o screen.bmp   -> what the display shows now, 800x480 16-bit BMP (top row first)
#include "options.h"
#if DSP_MODEL==DSP_RGB800
#include <WiFi.h>
#include <esp_heap_caps.h>
#include "health.h"
extern const uint16_t* rgb800Framebuffer();

static void shotTask(void*) {
  static constexpr int W = 800, H = 480;
  static constexpr size_t HDR = 14 + 40 + 12, PIX = (size_t)W * H * 2;
  WiFiServer srv(8081);
  vTaskDelay(pdMS_TO_TICKS(10000));                   // after WiFi is up
  srv.begin();
  uint8_t* snap = nullptr;
  for (;;) {
    WiFiClient c = srv.accept();
    if (!c) { vTaskDelay(pdMS_TO_TICKS(200)); continue; }
    c.setTimeout(3);
    const uint32_t t = millis();
    while (c.connected() && millis() - t < 2000) {    // read the request up to the empty line
      String l = c.readStringUntil('\n');
      if (l.length() <= 1) break;
    }
    if (!snap) snap = (uint8_t*)heap_caps_malloc(HDR + PIX, MALLOC_CAP_SPIRAM);
    const uint16_t* fb = rgb800Framebuffer();
    if (!snap || !fb) { c.print("HTTP/1.0 503 Unavailable\r\n\r\n"); c.stop(); continue; }
    uint8_t* h = snap;
    memset(h, 0, HDR);
    auto put32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
    h[0] = 'B'; h[1] = 'M';
    put32(2, HDR + PIX); put32(10, HDR);
    put32(14, 40); put32(18, W); put32(22, (uint32_t)-H);
    h[26] = 1; h[28] = 16; put32(30, 3 /*BI_BITFIELDS*/); put32(34, PIX);
    put32(54, 0xF800); put32(58, 0x07E0); put32(62, 0x001F);
    memcpy(snap + HDR, fb, PIX);                      // one copy: the picture can't change while it is sent
    c.printf("HTTP/1.0 200 OK\r\nContent-Type: image/bmp\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (unsigned)(HDR + PIX));
    size_t sent = 0;
    while (sent < HDR + PIX && c.connected()) {
      const size_t n = c.write(snap + sent, min((size_t)8192, HDR + PIX - sent));
      if (!n) break;
      sent += n;
    }
    c.stop();
    char m[48]; snprintf(m, sizeof m, "screenshot %u KB in %lu ms", (unsigned)(sent >> 10), millis() - t); healthEvent(m);
  }
}

void screenshotBegin() { xTaskCreatePinnedToCore(shotTask, "shot", 4096, nullptr, 1, nullptr, 0); }
#else
void screenshotBegin() {}
#endif
