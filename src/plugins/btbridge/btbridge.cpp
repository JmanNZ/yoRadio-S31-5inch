#include "btbridge.h"
#include <esp_log.h>

#ifdef USE_BT_BRIDGE_PLUGIN
#include <Preferences.h>
#include <esp_heap_caps.h>
#include "BluetoothA2DPSource.h"
#include "../../core/es8389.h"
#include "../../core/display.h"
#include "../../core/health.h"

BtBridgePlugin btbridgePlugin;
static BluetoothA2DPSource a2dp;
static Preferences prefs;

void btbridgePluginInit() { pm.add(&btbridgePlugin); }

// ---------------------------------------------------------------- audio ring buffer
// Single producer (audio task, 48 kHz) / single consumer (BT task, 44.1 kHz). int16 stereo frames.
static constexpr uint32_t RB_FRAMES  = 32768;            // ~680 ms at 48 kHz (PSRAM)
static constexpr uint32_t RB_PREFILL = 9600;             // start/restart output after 200 ms buffered (85 ms was too little: link pauses)
static constexpr uint32_t RB_HIGH    = 26000;            // clock drift: too full -> drop back to RB_PREFILL
static int16_t* rb = nullptr;
static volatile uint32_t rbW = 0, rbR = 0;               // free-running frame counters
static volatile bool rbRunning = false;
static uint32_t phaseQ16 = 0;                            // resampler position between frame rbR and rbR+1
static constexpr uint32_t STEP_Q16 = (uint32_t)((48000ULL << 16) / 44100);   // 1.0884 in Q16
static volatile uint32_t underruns = 0, drops = 0;
// diagnostics (shown in /get?bt=1): audio hook calls, frames fed, BT pulls, peak level fed
static volatile uint32_t hookCalls = 0, fedFrames = 0, pullCalls = 0, pulledFrames = 0;
static volatile int32_t  peakFed = 0;
static volatile uint32_t pullGap = 0, feedGap = 0;       // longest pause (ms) since the last report in the flight recorder
static inline void gap(uint32_t& last, volatile uint32_t& worst) {
  uint32_t t = millis();
  if (last && t - last > worst) worst = t - last;
  last = t;
}

static inline uint32_t rbLevel() { return rbW - rbR; }

// The Bluetooth stack throws audio away when the radio link falls behind ("TX Q overflow", btc_a2dp_source.c).
// It only says so in a warning, so count those lines on their way to the serial port.
static volatile uint32_t txqDrops = 0;
static vprintf_like_t prevLog = nullptr;
static int logHook(const char* fmt, va_list args) {
  if (strstr(fmt, "TX Q overflow")) txqDrops++;
  return prevLog ? prevLog(fmt, args) : vprintf(fmt, args);
}

void audio_process_i2s(int32_t* outBuff, int16_t validSamples, bool* continueI2S) {
  healthAudio();
  btbridgePlugin.feed(outBuff, validSamples);   // I2S output keeps running (it paces the decoder)
}

void BtBridgePlugin::feed(const int32_t* frames, int16_t count) {
  hookCalls++;
  if (!connected || !rb || count <= 0) return;
  static uint32_t last = 0;
  gap(last, feedGap);
  uint32_t w = rbW;
  for (int16_t i = 0; i < count; i++) {
    if (w - rbR >= RB_FRAMES - 1) break;               // full: drop the rest of this block
    uint32_t k = (w % RB_FRAMES) * 2;
    rb[k]     = (int16_t)(frames[2 * i] >> 16);
    rb[k + 1] = (int16_t)(frames[2 * i + 1] >> 16);
    int32_t a = rb[k] < 0 ? -rb[k] : rb[k];
    if (a > peakFed) peakFed = a;
    w++;
  }
  fedFrames += w - rbW;
  rbW = w;
}

int32_t BtBridgePlugin::pull(int16_t* out, int32_t frames) {
  pullCalls++;
  static uint32_t last = 0;
  gap(last, pullGap);
  pulledFrames += frames;
  if (!rb) { memset(out, 0, frames * 4); return frames; }
  uint32_t lvl = rbLevel();
  if (!rbRunning) {
    if (lvl < RB_PREFILL) { memset(out, 0, frames * 4); return frames; }
    rbRunning = true;
  }
  if (lvl > RB_HIGH) {                                   // producer clock faster than BT: skip ahead
    rbR = rbW - RB_PREFILL;
    drops++;
  }
  // The speaker's clock is a little off from ours: speed up or slow down by up to 0.06% (inaudible)
  // instead of letting the buffer run full or empty.
  const uint32_t step = STEP_Q16 + constrain(((int32_t)lvl - (int32_t)RB_PREFILL) / 256, -40, 40);
  for (int32_t i = 0; i < frames; i++) {
    uint32_t adv = phaseQ16 >> 16;
    if (adv) { rbR += adv; phaseQ16 &= 0xFFFF; }
    if (rbW - rbR < 2) {                                 // underrun: silence, re-prefill
      memset(out + i * 2, 0, (frames - i) * 4);
      rbRunning = false;
      underruns++;
      break;
    }
    uint32_t a = (rbR % RB_FRAMES) * 2, b = ((rbR + 1) % RB_FRAMES) * 2;
    int32_t f = phaseQ16 & 0xFFFF;
    out[i * 2]     = (int16_t)(rb[a]     + (((int32_t)rb[b]     - rb[a])     * f >> 16));
    out[i * 2 + 1] = (int16_t)(rb[a + 1] + (((int32_t)rb[b + 1] - rb[a + 1]) * f >> 16));
    phaseQ16 += step;
  }
  return frames;
}

// ---------------------------------------------------------------- BT stack callbacks
static int32_t cbData(Frame* frame, int32_t count) { return btbridgePlugin.pull((int16_t*)frame, count); }
static bool cbFound(const char* ssid, esp_bd_addr_t bda, int rssi) { return btbridgePlugin.onDeviceFound(ssid, bda, rssi); }
static void cbConn(esp_a2d_connection_state_t st, void*) { btbridgePlugin.onConnState((int)st); }
// The library starts inquiries on its own (auto-reconnect retries exhausted -> endless discovery),
// which hogs the radio WiFi needs and blocks paging. Only allow the ones we asked for.
static volatile bool unwantedDiscovery = false, btDiscActive = false;
static void cbDisc(esp_bt_gap_discovery_state_t st) {
  btDiscActive = (st == ESP_BT_GAP_DISCOVERY_STARTED);
  if (btDiscActive) unwantedDiscovery = true;                         // on_loop() decides
}

// Reconnect to the last speaker (the library's own auto-reconnect never learns the address here, and
// falls back to endless scanning). Saved in Preferences whenever a speaker connects.
static uint8_t  lastBda[6];
static bool     haveLast = false;          // lastBda valid
static String   lastName;
static bool     wantConn = true;           // false after a manual Disconnect
static bool     stackReady = false;        // stack-up handler finished (it ends by starting a discovery)
static uint32_t nextTryMs = 0;
static uint8_t  tries = 0;
static volatile bool newConnection = false;   // set in the BT task, handled in on_loop()

// Scan/connect requests wait here until the link and any inquiry are really idle: Bluedroid silently
// drops a connect while another one is in flight, and an inquiry fights with paging/closing links.
enum { OP_NONE, OP_SCAN, OP_CONNECT };
static uint8_t  op = OP_NONE, opTries = 0, opBda[6];
static String   opName;
static uint32_t opSince = 0, opNotBefore = 0, scanDoneMs = 0;
static volatile int  linkState = ESP_A2D_CONNECTION_STATE_DISCONNECTED;

static void startOp(uint8_t o) { op = o; opTries = 0; opSince = opNotBefore = millis(); scanDoneMs = 0; }
static uint32_t scanId = 0;

static void retryIn(uint32_t ms) { tries = 0; nextTryMs = millis() + ms; }

static String bdaStr(const uint8_t* b) {
  char s[18];
  snprintf(s, sizeof s, "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
  return String(s);
}
static bool strBda(const String& m, uint8_t* b) {
  unsigned v[6];
  if (sscanf(m.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) b[i] = (uint8_t)v[i];
  return true;
}

bool BtBridgePlugin::onDeviceFound(const char* devName, const uint8_t* bda, int rssi) {
  if (!scanning) return false;                           // never let the library auto-connect
  String m = bdaStr(bda);
  xSemaphoreTake(cacheMutex, portMAX_DELAY);
  bool known = false;
  for (auto& d : scanList)
    if (d.mac == m) { d.rssi = rssi; if (devName && *devName) d.name = devName; known = true; }
  if (!known && scanList.size() < 20)
    scanList.push_back({ (int)scanList.size(), m, rssi, devName ? String(devName) : String("") });
  xSemaphoreGive(cacheMutex);
  return false;
}

void BtBridgePlugin::onConnState(int st) {
  linkState = st;
  bool was = connected;
  connected = (st == ESP_A2D_CONNECTION_STATE_CONNECTED);
  if (connected && !was) {
    rbR = rbW; rbRunning = false; phaseQ16 = 0;
    newConnection = true;
  } else if (!connected && was) {
    healthEvent("BT disconnected");
    log_i("[BT] disconnected");
  }
  applyMute();
}

// Speakers off while a BT speaker is playing; back on when it disconnects or BT is turned off.
void BtBridgePlugin::applyMute() {
#if defined(ES8389_SDA)
  es8389_set_bt_mute(btOn && connected);
#endif
}

// ---------------------------------------------------------------- control (main loop task)
void BtBridgePlugin::on_setup() {
  cmdQueue   = xQueueCreate(8, sizeof(String*));
  cacheMutex = xSemaphoreCreateMutex();
  prefs.begin("btcfg", false);
  vol = prefs.getInt("vol", 100);
  String m = prefs.getString("mac", "");
  lastName = prefs.getString("name", "");
  haveLast = m.length() && strBda(m, lastBda);
  if (prefs.getBool("on", false)) setOn(true);           // on_loop() reconnects to the last speaker
}

void BtBridgePlugin::sendCommand(const String& cmd) {
  if (!cmdQueue) return;
  String* heapCopy = new String(cmd);
  if (xQueueSend(cmdQueue, &heapCopy, 0) != pdTRUE) delete heapCopy;
}

void BtBridgePlugin::on_loop() {
  String* queued;
  while (cmdQueue && xQueueReceive(cmdQueue, &queued, 0) == pdTRUE) {
    execute(*queued);
    delete queued;
  }
  if (newConnection) {                                   // remember the speaker that just connected
    newConnection = false;
    uint8_t b[6];
    memcpy(b, *a2dp.get_last_peer_address(), 6);
    String m = bdaStr(b), n;
    xSemaphoreTake(cacheMutex, portMAX_DELAY);
    if (mac == m) n = name;
    for (auto& d : scanList) if (d.mac == m && d.name.length()) n = d.name;
    if (!n.length() && haveLast && !memcmp(b, lastBda, 6)) n = lastName;
    mac = m;
    name = n;
    xSemaphoreGive(cacheMutex);
    if (!haveLast || memcmp(b, lastBda, 6) || n != lastName) {
      xSemaphoreTake(cacheMutex, portMAX_DELAY);         // getUi() reads these from the display task
      memcpy(lastBda, b, 6);
      haveLast = true;
      lastName = n;
      xSemaphoreGive(cacheMutex);
      prefs.putString("mac", m);
      prefs.putString("name", n);
    }
    healthEvent("BT connected");
    log_i("[BT] connected to %s %s", n.c_str(), m.c_str());
  }
  static bool shownConn = false;
  if (shownConn != isConnected()) {                      // badge on the player screen
    shownConn = isConnected();
    display.putRequest(BTSTATE);
  }
  static bool wasConnected = false;
  if (wasConnected && !connected) retryIn(10000);        // speaker off / out of range
  wasConnected = connected;
  static uint32_t lastKick = 0;
  if (connected && !btOn && millis() - lastKick > 3000) { // speaker connected by itself while BT is off
    lastKick = millis();
    a2dp.disconnect();
  }
  runOp();
  if (btOn && wantConn && haveLast && stackReady && op == OP_NONE && !scanning && !btDiscActive &&
      linkState == ESP_A2D_CONNECTION_STATE_DISCONNECTED && (int32_t)(millis() - nextTryMs) >= 0) {
    if (tries < 255) tries++;
    nextTryMs = millis() + (tries < 3 ? 30000 : 90000);  // paging starves WiFi (measured: stream ran dry): be gentle
    healthEvent("BT reconnect attempt");
    log_i("[BT] reconnecting to %s %s (try %u)", lastName.c_str(), bdaStr(lastBda).c_str(), tries);
    esp_bd_addr_t a;
    memcpy(a, lastBda, 6);
    a2dp.connect_to_address(a);
  }
  if (unwantedDiscovery) {
    unwantedDiscovery = false;
    if (!stackReady) {
      stackReady = true;
      retryIn(1000);
      opSince = millis();
      // Don't shorten the page timeout (5.12 s): at 2.56 s a speaker that listens only every 2.56 s was never reached.
    }
    if (!scanning) {
      a2dp.cancel_discovery();
      log_i("[BT] cancelled library-initiated discovery (radio is shared with WiFi)");
    }
  }
  if (scanning && millis() - scanStartMs > 12000) {      // scan window over: stop inquiry (radio is shared with WiFi)
    scanning = false;
    scanDoneMs = millis();
    a2dp.cancel_discovery();
    retryIn(30000);                                      // time to pick a device before going back to the last one
    log_i("[BT] scan done, %u device(s)", (unsigned)scanList.size());
  }
  static uint32_t lastGap = 0, seenU = 0, seenD = 0;
  if (millis() - lastGap > 5000) {
    lastGap = millis();
    uint32_t u = underruns, d = drops, q = txqDrops;
    static uint32_t seenQ = 0;
    if (connected && (u != seenU || d != seenD || q != seenQ)) {
      char b[80];
      snprintf(b, sizeof b, "BT gap: empty %lu full %lu lost %lu, pause link %lu audio %lu ms", (unsigned long)(u - seenU),
               (unsigned long)(d - seenD), (unsigned long)(q - seenQ), (unsigned long)pullGap, (unsigned long)feedGap);
      healthEvent(b);
    }
    seenU = u; seenD = d; seenQ = q;
    pullGap = feedGap = 0;
  }
  static uint32_t lastStat = 0;
  if (connected && millis() - lastStat > 30000) {
    lastStat = millis();
    log_i("[BT] buffer %lu frames, underruns %lu, drops %lu", (unsigned long)rbLevel(),
          (unsigned long)underruns, (unsigned long)drops);
  }
}

void BtBridgePlugin::startStack() {
  if (stackStarted) return;
  if (!rb) rb = (int16_t*)heap_caps_malloc(RB_FRAMES * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!prevLog) { prevLog = esp_log_set_vprintf(logHook); esp_log_level_set("BT_APPL", ESP_LOG_WARN); }
  a2dp.set_local_name(HOSTNAME);
  a2dp.set_ssp_enabled(true);
  a2dp.set_ssid_callback(cbFound);
  a2dp.set_on_connection_state_changed(cbConn);
  a2dp.set_discovery_mode_callback(cbDisc);
  a2dp.set_data_callback_in_frames(cbData);
  a2dp.set_auto_reconnect(false);                         // on_loop() does it
  a2dp.start(HOSTNAME);                                   // no device has our own name -> nothing auto-pairs
  a2dp.set_volume((uint8_t)(vol * 127 / 100));
  stackStarted = true;
  log_i("[BT] A2DP source started (ring %u frames in PSRAM)", (unsigned)RB_FRAMES);
}

void BtBridgePlugin::setOn(bool on) {
  if (on) {
    startStack();
    btOn = true;
    wantConn = true;
    retryIn(500);
  } else {
    btOn = false;
    op = OP_NONE;
    scanDoneMs = 0;
    if (scanning) { scanning = false; a2dp.cancel_discovery(); }
    if (connected) a2dp.disconnect();
  }
  prefs.putBool("on", btOn);
  applyMute();
}

void BtBridgePlugin::connectTo(const uint8_t* bda, const String& devName) {
  wantConn = true;
  scanning = false;
  memcpy(opBda, bda, 6);
  opName = devName;
  startOp(OP_CONNECT);
}

void BtBridgePlugin::runOp() {
  if (op == OP_NONE || !btOn || !stackReady) return;
  uint32_t now = millis();
  if ((int32_t)(now - opNotBefore) < 0) return;
  if (op == OP_CONNECT && connected && !memcmp(*a2dp.get_last_peer_address(), opBda, 6)) {
    op = OP_NONE;                                         // done (possibly by an attempt already in flight)
    return;
  }
  bool linkBusy = linkState != ESP_A2D_CONNECTION_STATE_DISCONNECTED && now - opSince < 12000;
  bool discBusy = btDiscActive && now - opSince < 4000;
  if (linkBusy || discBusy) {
    opNotBefore = now + 400;
    static uint32_t asked = 0;
    if (now - asked > 2000) {
      asked = now;
      if (btDiscActive) a2dp.cancel_discovery();
      if (connected) a2dp.disconnect();
    }
    return;
  }
  if (op == OP_SCAN) {
    op = OP_NONE;
    scanning = true;
    scanStartMs = now;
    a2dp.start_discovery();
    healthEvent("BT scan");
    log_i("[BT] scanning...");
    return;
  }
  if (opTries >= 4) {                                     // give up; on_loop() goes back to the last good speaker
    log_w("[BT] could not connect to %s", opName.c_str());
    op = OP_NONE;
    retryIn(15000);
    return;
  }
  opTries++;
  opSince = now;
  opNotBefore = now + 2000;                               // let the stack report CONNECTING
  xSemaphoreTake(cacheMutex, portMAX_DELAY);
  mac = bdaStr(opBda);
  name = opName;
  xSemaphoreGive(cacheMutex);
  healthEvent("BT connect attempt");
  log_i("[BT] connecting to %s %s (try %u)", opName.c_str(), mac.c_str(), opTries);
  esp_bd_addr_t a;
  memcpy(a, opBda, 6);
  a2dp.connect_to_address(a);                             // library wrapper (keeps its state machine right)
}

void BtBridgePlugin::execute(const String& raw) {
  String c = raw;
  c.trim();
  String u = c;
  u.toUpperCase();
  if (u == "BT ON" || u == "BT OFF") {
    setOn(u == "BT ON");
  } else if (u == "SCAN") {
    if (!btOn) setOn(true);
    xSemaphoreTake(cacheMutex, portMAX_DELAY);
    scanList.clear();
    scanId++;
    xSemaphoreGive(cacheMutex);
    scanning = false;
    startOp(OP_SCAN);
  } else if (u.startsWith("CONNECT ")) {
    String arg = c.substring(8);
    arg.trim();
    uint8_t bda[6];
    String devName;
    bool ok = false;
    xSemaphoreTake(cacheMutex, portMAX_DELAY);
    if (arg.indexOf(':') > 0) {
      ok = strBda(arg, bda);
      if (ok && haveLast && !memcmp(bda, lastBda, 6)) devName = lastName;
      for (auto& d : scanList) if (d.mac.equalsIgnoreCase(arg) && d.name.length()) devName = d.name;
    } else {
      int idx = arg.toInt();
      for (auto& d : scanList)
        if (d.idx == idx) { ok = strBda(d.mac, bda); devName = d.name; }
    }
    xSemaphoreGive(cacheMutex);
    if (ok) { if (!btOn) setOn(true); connectTo(bda, devName); }
  } else if (u == "DISCONNECT") {
    op = OP_NONE;
    wantConn = false;                                     // stay disconnected until Connect / BT on / reboot
    if (connected) a2dp.disconnect();
  } else if (u.startsWith("VOL ")) {
    vol = constrain(c.substring(4).toInt(), 0, 100);
    prefs.putInt("vol", vol);
    if (stackStarted) a2dp.set_volume((uint8_t)(vol * 127 / 100));
  }
}

void BtBridgePlugin::getUi(BtUi& u) {
  xSemaphoreTake(cacheMutex, portMAX_DELAY);
  u.on = btOn;
  u.connected = isConnected();
  u.scanning = scanning || op == OP_SCAN;
  u.connecting = !connected && (op == OP_CONNECT || linkState == ESP_A2D_CONNECTION_STATE_CONNECTING);
  u.scanDone = scanDoneMs && millis() - scanDoneMs < 25000;
  u.vol = vol;
  u.scanId = scanId;
  u.mac = mac;
  u.name = name;
  u.lastMac = haveLast ? bdaStr(lastBda) : String("");
  u.lastName = lastName;
  u.devs = scanList;
  xSemaphoreGive(cacheMutex);
}

String BtBridgePlugin::getStatusJson() {
  xSemaphoreTake(cacheMutex, portMAX_DELAY);
  String json = "{";
  json += "\"found\":1,";
  json += "\"btOn\":" + String(btOn ? 1 : 0) + ",";
  json += "\"connected\":" + String(connected ? 1 : 0) + ",";
  json += "\"scanning\":" + String(scanning || op == OP_SCAN ? 1 : 0) + ",";
  json += "\"mac\":\"" + mac + "\",";
  json += "\"name\":\"" + name + "\",";
  json += "\"src\":48000,";
  json += "\"vol\":" + String(vol) + ",";
  json += "\"dbg\":{\"hook\":" + String(hookCalls) + ",\"fed\":" + String(fedFrames) + ",\"peak\":" + String(peakFed) +
          ",\"pulls\":" + String(pullCalls) + ",\"pulled\":" + String(pulledFrames) + ",\"buf\":" + String(rbLevel()) +
          ",\"running\":" + String(rbRunning ? 1 : 0) + ",\"under\":" + String(underruns) + ",\"drops\":" + String(drops) + ",\"lost\":" + String(txqDrops) + "},";
  json += "\"scanned\":[";
  for (size_t i = 0; i < scanList.size(); i++) {
    if (i) json += ",";
    String n = scanList[i].name;
    n.replace("\"", "'");
    json += "{\"idx\":" + String(scanList[i].idx) + ",\"mac\":\"" + scanList[i].mac + "\"" +
            ",\"rssi\":" + String(scanList[i].rssi) + ",\"name\":\"" + n + "\"}";
  }
  json += "]}";
  xSemaphoreGive(cacheMutex);
  return json;
}

#endif // USE_BT_BRIDGE_PLUGIN
