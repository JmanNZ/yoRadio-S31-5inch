#include "health.h"
#include "options.h"
#include "buildstamp.h"   // written by tools/build_stamp.py on every build
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include "player.h"
#include "sdstore.h"

static const char* const NAMES[HEALTH_COUNT] = { "main", "display" };
static volatile uint32_t last[HEALTH_COUNT], worst[HEALTH_COUNT];
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
struct Ev { uint32_t ms; char txt[76]; };
static Ev ev[24];
static uint32_t evN = 0;

void healthEvent(const char* what) {
  portENTER_CRITICAL(&mux);
  Ev& e = ev[evN++ % 24];
  e.ms = millis();
  strlcpy(e.txt, what, sizeof e.txt);
  portEXIT_CRITICAL(&mux);
}

#if configUSE_TRACE_FACILITY && configGENERATE_RUN_TIME_STATS
// CPU time per task, so a freeze can be blamed on somebody. Called from the display task only.
static constexpr int MAXT = 64;
struct Run { UBaseType_t id; uint32_t t; };
static Run base[MAXT];
static int baseN = 0;
static uint32_t baseMs = 0;
static TaskStatus_t* st = nullptr;
static void cpuSample(char* blame, size_t len) {     // blame = busiest tasks since the previous sample
  if (!st) st = (TaskStatus_t*)heap_caps_malloc(MAXT * sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM);
  if (!st) return;
  int n = uxTaskGetSystemState(st, MAXT, nullptr);
  if (blame) {
    uint32_t top[6] = { 0 };
    int who[6] = { -1, -1, -1, -1, -1, -1 };
    for (int i = 0; i < n; i++) {
      if (!strncmp(st[i].pcTaskName, "IDLE", 4)) continue;
      uint32_t b = 0;
      for (int k = 0; k < baseN; k++) if (base[k].id == st[i].xTaskNumber) b = base[k].t;
      uint32_t d = (uint32_t)st[i].ulRunTimeCounter - b;
      for (int k = 0; k < 6; k++) if (d > top[k]) {
        for (int m = 5; m > k; m--) { top[m] = top[m - 1]; who[m] = who[m - 1]; }
        top[k] = d; who[k] = i;
        break;
      }
    }
    int o = snprintf(blame, len, "cpu in %lu ms:", (unsigned long)(millis() - baseMs));
    for (int k = 0; k < 6 && who[k] >= 0 && o < (int)len; k++)
      o += snprintf(blame + o, len - o, " %.10s %lu", st[who[k]].pcTaskName, (unsigned long)(top[k] / 1000));
  }
  baseN = n;
  for (int i = 0; i < n; i++) base[i] = { st[i].xTaskNumber, (uint32_t)st[i].ulRunTimeCounter };
  baseMs = millis();
}
#else
static void cpuSample(char* blame, size_t len) { if (blame) strlcpy(blame, "no cpu statistics in this build", len); }
static uint32_t baseMs = 0;
#endif

static char cpuNow[160] = "";                        // busiest tasks over the last second
static volatile uint32_t fps = 0;

static uint32_t freeInt() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }

void healthTick(uint8_t l) {
  uint32_t now = millis(), gap = last[l] ? now - last[l] : 0;
  last[l] = now;
  if (gap > worst[l]) worst[l] = gap;
  char b[76];
  if (gap > 700) {
    snprintf(b, sizeof b, "%s loop stalled %lu ms, int free %lu", NAMES[l], (unsigned long)gap, (unsigned long)freeInt());
    healthEvent(b);
    log_w("[HEALTH] %s", b);
    if (l == HEALTH_DISPLAY) {
      cpuSample(b, sizeof b);
      healthEvent(b);
      log_w("[HEALTH] %s", b);
    }
  }
  if (l == HEALTH_DISPLAY) {
    static uint32_t frames = 0;
    frames++;
    if (now - baseMs > 1000) {
      fps = frames * 1000 / (now - baseMs);
      frames = 0;
      cpuSample(cpuNow, sizeof cpuNow);
    }
  }
  static bool low = false;
  if (l == HEALTH_MAIN) {
    uint32_t f = freeInt();
    if (!low && f < 20000) {
      low = true;
      snprintf(b, sizeof b, "low internal memory: %lu", (unsigned long)f);
      healthEvent(b);
      log_w("[HEALTH] %s", b);
    } else if (low && f > 30000) low = false;
    static bool empty = false;                    // audio input buffer ran dry = network too slow
    bool e = player.isRunning() && player.inBufferFilled() < 2000;
    if (e && !empty) healthEvent("audio buffer empty");
    empty = e;
  }
}

static volatile uint32_t audioLast = 0, audioWorst = 0, audioLate = 0;
void healthAudio() {                              // audio task: keep it cheap
  uint32_t now = millis(), gap = now - audioLast;
  if (audioLast && gap > 60 && gap < 1500) {      // longer = stopped or changing station
    audioLate = audioLate + 1;
    if (gap > audioWorst) audioWorst = gap;
    if (gap > 100) {
      char b[40];
      snprintf(b, sizeof b, "audio held up %lu ms", (unsigned long)gap);
      healthEvent(b);
    }
  }
  audioLast = now;
}

const char* fwVersion() {                         // "0.9.720-s31.20261207.2150" (no spaces: the web pages use it in URLs)
  return YOVERSION "-s31." BUILD_STAMP;
}

String healthJson() {
  static const char* const RR[] = { "unknown", "power on", "external", "software", "PANIC", "interrupt watchdog", "task watchdog",
                                    "other watchdog", "deep sleep", "BROWNOUT", "sdio", "usb", "jtag", "efuse", "power glitch", "cpu lockup" };
  int r = esp_reset_reason();
  String j = "{\"fw\":\"" + String(fwVersion()) + "\",\"uptime_s\":" + String(millis() / 1000) + ",\"last_reset\":\"" + (r >= 0 && r < 16 ? RR[r] : "?") + "\"";
  j += ",\"int_free\":" + String(freeInt());
  j += ",\"int_min\":" + String(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  j += ",\"int_largest\":" + String(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  j += ",\"psram_free\":" + String(heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  j += ",\"sd\":\"" + sdStoreInfo() + "\"";
  j += ",\"rssi\":" + String(WiFi.RSSI()) + ",\"audio_buf\":" + String(player.inBufferFilled());
  for (int i = 0; i < HEALTH_COUNT; i++) j += String(",\"") + NAMES[i] + "_worst_ms\":" + String(worst[i]);
  j += ",\"audio_worst_ms\":" + String(audioWorst) + ",\"audio_late\":" + String(audioLate);
  j += ",\"audio_stack_free\":" + String(player.getHighWatermark());   // lowest ever, bytes
  j += ",\"display_fps\":" + String(fps) + ",\"busiest\":\"" + String(cpuNow) + "\"";
#if DSP_MODEL==DSP_RGB800
  extern const char* widgetProfile();
  j += String(",\"widgets_ms\":\"") + widgetProfile() + "\"";       // top,left:ms per second
#endif
  j += ",\"events\":[";
  static Ev copy[24];
  portENTER_CRITICAL(&mux);
  memcpy(copy, ev, sizeof copy);
  uint32_t n = evN;
  portEXIT_CRITICAL(&mux);
  for (uint32_t i = n > 24 ? n - 24 : 0; i < n; i++) {
    String t = copy[i % 24].txt;
    t.replace("\\", "/");
    t.replace("\"", "'");
    j += String(i == (n > 24 ? n - 24 : 0) ? "" : ",") + "\"" + String(copy[i % 24].ms / 1000) + "s " + t + "\"";
  }
  return j + "]}";
}
