#include "options.h"
#if defined(CONFIG_IDF_TARGET_ESP32S31)
#include "sdstore.h"
#include <SPI.h>
#include <SD.h>
#include <esp_heap_caps.h>
#include "health.h"

// SPI mode, not SDMMC: on the S31 (core 4.0.0 / IDF 6.1.1) sdmmc_host_init() never returns and the
// main loop hangs with it (audio stops). Same slot pins: CLK 24, CMD 25 = MOSI, D0 20 = MISO, D3 23 = CS.
static constexpr int PIN_CLK = 24, PIN_MOSI = 25, PIN_MISO = 20, PIN_CS = 23;
static constexpr uint32_t SD_HZ = 10000000;   // plenty for logos; 20 MHz once left the card hung

static SPIClass sdSpi(FSPI);
static bool s_ready = false;
static int s_intCost = 0;      // internal RAM the mount took

bool sdStoreBegin() {
  if (s_ready) return true;
  const size_t intBefore = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t t = millis();
  pinMode(19, OUTPUT);         // card power switch gate (R10, not fitted on this board): low = on
  digitalWrite(19, LOW);
  pinMode(21, INPUT_PULLUP);   // D1, D2 unused in SPI mode: keep them high
  pinMode(22, INPUT_PULLUP);
  sdSpi.begin(PIN_CLK, PIN_MISO, PIN_MOSI, PIN_CS);
  // A card left in the middle of a transfer by a restart (its power is never switched off): clock it until it
  // has sent what it wanted to send, then let SD.begin reset it.
  pinMode(PIN_CS, OUTPUT);
  digitalWrite(PIN_CS, HIGH);
  sdSpi.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (int i = 0; i < 10; i++) sdSpi.transfer(0xFF);
  digitalWrite(PIN_CS, LOW);
  for (int i = 0; i < 1100; i++) sdSpi.transfer(0xFF);
  digitalWrite(PIN_CS, HIGH);
  for (int i = 0; i < 4; i++) sdSpi.transfer(0xFF);
  sdSpi.endTransaction();
  bool ok = false;
  for (int tries = 0; tries < 2 && !ok; tries++) {
    ok = SD.begin(PIN_CS, sdSpi, SD_HZ, "/sdcard", 4);
    if (!ok) { SD.end(); delay(50); }
  }
  const uint32_t tMount = millis() - t;
  if (!ok) {
    SD.end();
    sdSpi.end();
    log_w("[SD] no card (%lu ms)", millis() - t);
    healthEvent("SD mount failed");
    return false;
  }
  s_ready = true;
  s_intCost = (int)intBefore - (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (!SD.exists("/logos")) SD.mkdir("/logos");
  const uint32_t tAll = millis() - t;
  log_i("[SD] %s, mount %lu ms, total %lu ms, internal RAM used %d bytes", sdStoreInfo(false).c_str(), tMount, tAll, s_intCost);
  char m[48]; snprintf(m, sizeof m, "SD mounted: %lu ms, +logos %lu ms", tMount, tAll); healthEvent(m);
  return true;
}

bool sdStoreReady() { return s_ready; }

static volatile uint32_t s_faultAt = 0;               // 0 = no fault
static int s_remounts = 0;
void sdStoreFault(const char* what) {
  if (!s_ready) return;
  s_ready = false;                                    // every user checks sdStoreReady() first
  s_faultAt = millis() | 1;
  char m[64]; snprintf(m, sizeof m, "SD fault (%s): card off", what); healthEvent(m);
  log_e("[SD] %s", m);
}

static volatile int s_req = 0;
void sdStoreRequest(int r) { s_req = r; }
void sdStoreLoop() {
  if (s_faultAt && millis() - s_faultAt > 20000) {    // after a fault: the other tasks have let go, try again
    s_faultAt = 0;
    if (s_remounts++ < 3) {
      SD.end();
      sdSpi.end();
      if (!sdStoreBegin()) s_faultAt = millis() | 1;
    }
  }
  const int r = s_req;
  if (!r) return;
  s_req = 0;
  if (r == 1) sdStoreBegin();
  else if (r == 2) { SD.end(); sdSpi.end(); s_ready = false; healthEvent("SD ended"); }
}

// ---------------------------------------------------------------- card test
static volatile bool s_testBusy = false;
static String s_testRes = "not run";
static portMUX_TYPE s_testMux = portMUX_INITIALIZER_UNLOCKED;
static void testSet(const String& s) { portENTER_CRITICAL(&s_testMux); s_testRes = s; portEXIT_CRITICAL(&s_testMux); }
String sdStoreTestResult() { portENTER_CRITICAL(&s_testMux); String r = s_testRes; portEXIT_CRITICAL(&s_testMux); return r; }

static uint32_t xs(uint32_t& x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static size_t testSize(int i) { uint32_t x = 0x9E3779B9u * (i + 1); xs(x); xs(x); return 512 + x % (80 * 1024); }   // 0.5..80 KB
static void testFill(uint8_t* b, size_t n, int i, size_t off) {   // content depends on file number and position
  for (size_t k = 0; k < n; k += 4) {
    uint32_t x = 0x2545F491u ^ (i * 0x10001u) ^ (uint32_t)(off + k); xs(x); xs(x);
    for (size_t m = 0; m < 4 && k + m < n; m++) b[k + m] = x >> (8 * m);
  }
}

static int s_testFiles = 300;
static void testTask(void*) {
  const int N = s_testFiles;
  static constexpr size_t CH = 4096;
  uint8_t* a = (uint8_t*)heap_caps_malloc(CH, MALLOC_CAP_SPIRAM);
  uint8_t* b = (uint8_t*)heap_caps_malloc(CH, MALLOC_CAP_SPIRAM);
  int wErr = 0, rErr = 0, bad = 0, delErr = 0, done = 0;
  uint64_t bytes = 0;
  uint32_t worst = 0, tW = 0, tR = 0;
  String firstErr;
  char m[200];
  if (!a || !b) { testSet("FAILED: no memory"); goto out; }
  if (!SD.exists("/sdtest")) SD.mkdir("/sdtest");
  {
    uint32_t t0 = millis();
    for (int i = 0; i < N && s_ready; i++) {          // write
      char p[32]; snprintf(p, sizeof p, "/sdtest/t%03d.bin", i);
      const size_t n = testSize(i);
      const uint32_t t = millis();
      File f = SD.open(p, "w");
      bool ok = (bool)f;
      for (size_t off = 0; ok && off < n; off += CH) { const size_t c = min(CH, n - off); testFill(a, c, i, off); ok = f.write(a, c) == c; }
      if (f) f.close();
      worst = max(worst, millis() - t);
      if (!ok) { wErr++; if (firstErr.isEmpty()) firstErr = String("write ") + p; }
      bytes += n;
      if (i % 10 == 9) { snprintf(m, sizeof m, "running: written %d/%d", i + 1, N); testSet(m); }
      vTaskDelay(2);
    }
    tW = millis() - t0;
    t0 = millis();
    for (int i = 0; i < N && s_ready; i++) {          // read back and compare
      char p[32]; snprintf(p, sizeof p, "/sdtest/t%03d.bin", i);
      const size_t n = testSize(i);
      const uint32_t t = millis();
      File f = SD.open(p, "r");
      bool ok = f && f.size() == n, same = true;
      for (size_t off = 0; ok && off < n; off += CH) {
        const size_t c = min(CH, n - off);
        ok = f.read(b, c) == c;
        testFill(a, c, i, off);
        if (ok && memcmp(a, b, c)) same = false;
      }
      if (f) f.close();
      worst = max(worst, millis() - t);
      if (!ok) { rErr++; if (firstErr.isEmpty()) firstErr = String("read ") + p; }
      else if (!same) { bad++; if (firstErr.isEmpty()) firstErr = String("DIFFERENT ") + p; }
      done++;
      if (i % 10 == 9) { snprintf(m, sizeof m, "running: verified %d/%d", i + 1, N); testSet(m); }
      vTaskDelay(2);
    }
    tR = millis() - t0;
    for (int i = 0; i < N && s_ready; i++) {          // clean up
      char p[32]; snprintf(p, sizeof p, "/sdtest/t%03d.bin", i);
      if (!SD.remove(p)) delErr++;
      if (i % 20 == 19) vTaskDelay(2);
    }
    SD.rmdir("/sdtest");
  }
  {                                                   // root directory: only sane names expected
    String odd;
    File d = SD.open("/");
    if (d) {
      for (File f = d.openNextFile(); f; f = d.openNextFile()) {
        const char* nm = f.name();
        bool sane = *nm;
        for (const char* c = nm; *c; c++) if ((uint8_t)*c < 32 || strchr("\"*:<>?|$", *c)) sane = false;
        if (!sane && odd.length() < 60) odd += String(" '") + nm + "'";
        f.close();
      }
      d.close();
    }
    const bool pass = s_ready && !wErr && !rErr && !bad && done == N && odd.isEmpty();
    snprintf(m, sizeof m, "%s: %d files, %.1f MB; write %.0f KB/s, read %.0f KB/s; slowest file %lu ms; errors write %d read %d DIFFERENT %d delete %d%s%s%s%s",
             pass ? "PASS" : "FAIL", N, bytes / 1048576.0, tW ? bytes / 1.024 / tW : 0.0, tR ? bytes / 1.024 / tR : 0.0, (unsigned long)worst,
             wErr, rErr, bad, delErr, s_ready ? "" : "; CARD SWITCHED OFF", odd.length() ? "; odd root names:" : "", odd.c_str(),
             firstErr.length() ? (String("; first: ") + firstErr).c_str() : "");
    testSet(m);
    char e[76]; snprintf(e, sizeof e, "SD test %s", m); healthEvent(e);
    log_i("[SD] test %s", m);
  }
out:
  free(a); free(b);
  s_testBusy = false;
  vTaskDelete(nullptr);
}

String sdStoreTest(int files) {
  if (!s_ready) return "no card";
  if (s_testBusy) return "already running";
  s_testFiles = constrain(files, 1, 999);
  s_testBusy = true;
  testSet("running: starting");
  xTaskCreatePinnedToCore(testTask, "sdtest", 6144, nullptr, 1, nullptr, 0);   // core 0, low priority: audio is on core 1
  return "started: " + String(s_testFiles) + " files; see /get?sd=result";
}

String sdStoreInfo(bool used) {
  if (!s_ready) return "none";
  const char* type = "?";
  switch (SD.cardType()) {
    case CARD_MMC: type = "MMC"; break;
    case CARD_SD: type = "SD"; break;
    case CARD_SDHC: type = "SDHC"; break;
    default: break;
  }
  char b[96];
  if (used)   // the first count scans the whole FAT (slow on a big card): not at boot
    snprintf(b, sizeof(b), "%s %.1f GB, %llu MB used, SPI %lu MHz, int RAM %d", type, SD.totalBytes() / 1e9,
             SD.usedBytes() >> 20, (unsigned long)(SD_HZ / 1000000), s_intCost);
  else
    snprintf(b, sizeof(b), "%s %.1f GB, SPI %lu MHz", type, SD.cardSize() / 1e9, (unsigned long)(SD_HZ / 1000000));
  return b;
}
#else
#include "sdstore.h"
bool sdStoreBegin() { return false; }
bool sdStoreReady() { return false; }
String sdStoreInfo(bool) { return "none"; }
void sdStoreRequest(int) {}
void sdStoreLoop() {}
void sdStoreFault(const char*) {}
String sdStoreTest(int) { return "no card support"; }
String sdStoreTestResult() { return "no card support"; }
#endif
