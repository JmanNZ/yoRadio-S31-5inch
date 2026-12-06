#include "btscreen.h"
#if defined(USE_BT_BRIDGE_PLUGIN) && DSP_MODEL==DSP_RGB800
#include "dspcore.h"
#include "fonts/yo_freefonts.h"
#include "../core/config.h"

struct Rect { int16_t x, y, w, h; };
static const Rect R_BACK = { 10,   8, 150, 50 };
static const Rect R_ONOF = { 640,  8, 150, 50 };
static const Rect R_STAT = { 10,  68, 780, 40 };
static const Rect R_SCAN = { 10, 404, 240, 64 };
static const Rect R_DISC = { 260, 404, 260, 64 };
static const Rect R_VOLD = { 530, 404, 125, 64 };
static const Rect R_VOLU = { 665, 404, 125, 64 };
static constexpr int ROWS = 8;                          // 2 columns x 4
static Rect rowRect(int i) { return { (int16_t)(10 + (i % 2) * 395), (int16_t)(118 + (i / 2) * 70), 385, 62 }; }

enum { K_BACK, K_TITLE, K_ONOF, K_STAT, K_SCAN, K_DISC, K_VOLD, K_VOLU, K_ROW0, K_COUNT = K_ROW0 + ROWS };
static String   drawn[K_COUNT];                         // what each element shows now (skip if unchanged)
static BtUi     ui;
// Rows keep their place while the list grows, so a device can't move under the finger.
static String   rowMac[ROWS], rowName[ROWS];
static uint32_t shownScan = 0, lastDraw = 0;
static volatile bool dirty = false;

static bool in(const Rect& r, uint16_t x, uint16_t y) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

String yoFit(const GFXfont* f, String s, int w) {
  if (yoStringWidth(f, s.c_str()) <= w) return s;
  while (s.length() && yoStringWidth(f, (s + "...").c_str()) > w) {
    do { s.remove(s.length() - 1); } while (s.length() && (s[s.length() - 1] & 0xC0) == 0x80);
    if (s.length() && (s[s.length() - 1] & 0xC0) == 0xC0) s.remove(s.length() - 1);   // lone UTF-8 lead byte
  }
  return s + "...";
}

static void text(const Rect& r, const String& s, uint8_t level, uint16_t fg, uint16_t bg, bool center) {
  const GFXfont* f = yoScrollFont(level);
  String t = yoFit(f, s, r.w - 20);
  int16_t x = center ? r.x + (r.w - (int)yoStringWidth(f, t.c_str())) / 2 : r.x + 10;
  dsp.setFont(f);
  dsp.setTextSize(1);
  dsp.setCursor(x, r.y + (r.h - yoFontHeight(f)) / 2 + yoBaselineOffset(f));
  yoPrintUtf8(dsp, t.c_str(), fg, bg, f);
  dsp.setFont();
}

// style: 0 = hidden, 1 = outline, 2 = filled
static void button(int k, const Rect& r, const String& label, uint8_t style, uint8_t level = 2, bool center = true) {
  String key = String(style) + label;
  if (drawn[k] == key) return;
  drawn[k] = key;
  uint16_t bg = config.theme.background, c = config.theme.div;
  dsp.fillRect(r.x, r.y, r.w, r.h, style == 2 ? c : bg);
  if (!style) return;
  if (style == 1) dsp.drawRect(r.x, r.y, r.w, r.h, c);
  text(r, label, level, style == 2 ? bg : c, style == 2 ? c : bg, center);
}

static void label(int k, const Rect& r, const String& s, uint8_t level, uint16_t color, bool center) {
  if (drawn[k] == s) return;
  drawn[k] = s;
  dsp.fillRect(r.x, r.y, r.w, r.h, config.theme.background);
  text(r, s, level, color, config.theme.background, center);
}

static void updateRows() {
  if (ui.scanId != shownScan) {                         // new scan: start over
    shownScan = ui.scanId;
    for (int i = 0; i < ROWS; i++) { rowMac[i] = ""; rowName[i] = ""; }
  }
  auto put = [](const String& mac, const String& name) {
    if (!mac.length()) return;
    for (int i = 0; i < ROWS; i++) {                    // some devices only send their name later
      if (rowMac[i] == mac) { if (name.length()) rowName[i] = name; return; }
      if (!rowMac[i].length()) { rowMac[i] = mac; rowName[i] = name.length() ? name : mac; return; }
    }
  };
  put(ui.lastMac, ui.lastName);                         // last speaker first: one tap to reconnect
  for (auto& d : ui.devs) put(d.mac, d.name);
}

static void draw() {
  btbridgePlugin.getUi(ui);
  updateRows();
  button(K_BACK, R_BACK, "BACK", 1);
  label(K_TITLE, { 170, 8, 460, 50 }, "BLUETOOTH", 3, config.theme.meta, true);
  button(K_ONOF, R_ONOF, ui.on ? "ON" : "OFF", ui.on ? 2 : 1);

  String st;
  if (!ui.on)             st = "Off - tap OFF to turn Bluetooth on";
  else if (ui.scanning)   st = "Scanning... " + String((unsigned)ui.devs.size()) + " found";
  else if (ui.connected)  st = "Playing on " + (ui.name.length() ? ui.name : ui.mac) + "  -  volume " + String(ui.vol) + "%";
  else if (ui.connecting) st = "Connecting...";
  else if (ui.scanDone)   st = ui.devs.size() ? "Scan finished - " + String((unsigned)ui.devs.size()) + " found, tap one to connect"
                                              : String("Nothing found - is the speaker in pairing mode?");
  else                    st = rowMac[0].length() ? "Not connected - tap a speaker" : "Not connected - tap SCAN";
  label(K_STAT, R_STAT, st, 1, config.theme.title1, false);

  for (int i = 0; i < ROWS; i++) {
    bool show = ui.on && rowMac[i].length();
    button(K_ROW0 + i, rowRect(i), show ? rowName[i] : String(""),
           !show ? 0 : (ui.connected && rowMac[i] == ui.mac) ? 2 : 1, 1, false);
  }
  button(K_SCAN, R_SCAN, ui.scanning ? "SCANNING" : "SCAN", !ui.on ? 0 : ui.scanning ? 2 : 1);
  button(K_DISC, R_DISC, "DISCONNECT", ui.on && ui.connected ? 1 : 0);
  button(K_VOLD, R_VOLD, "VOL -", ui.on && ui.connected ? 1 : 0);
  button(K_VOLU, R_VOLU, "VOL +", ui.on && ui.connected ? 1 : 0);
  lastDraw = millis();
}

void btScreenOpen() {
  for (auto& d : drawn) d = "\x01";                     // matches nothing
  dirty = false;
  draw();
}

void btScreenInvalidate() { dirty = true; }

void btScreenLoop() {
  if (dirty) {
    dsp.fillRect(0, 0, dsp.width(), dsp.height(), config.theme.background);
    btScreenOpen();
  } else if (millis() - lastDraw > 300) {
    draw();
  }
}

bool btScreenTap(uint16_t x, uint16_t y) {              // acts on what is on the screen right now
  log_i("[BTUI] tap %u,%u", x, y);
  if (in(R_BACK, x, y)) return true;
  if (in(R_ONOF, x, y)) { btbridgePlugin.sendCommand(ui.on ? "BT OFF" : "BT ON"); return false; }
  if (!ui.on) return false;
  if (in(R_SCAN, x, y)) { if (!ui.scanning) btbridgePlugin.sendCommand("SCAN"); return false; }
  if (ui.connected) {
    if (in(R_DISC, x, y)) btbridgePlugin.sendCommand("DISCONNECT");
    if (in(R_VOLD, x, y)) btbridgePlugin.sendCommand("VOL " + String(max(0, ui.vol - 5)));
    if (in(R_VOLU, x, y)) btbridgePlugin.sendCommand("VOL " + String(min(100, ui.vol + 5)));
  }
  for (int i = 0; i < ROWS; i++)
    if (rowMac[i].length() && in(rowRect(i), x, y) && !(ui.connected && rowMac[i] == ui.mac))
      btbridgePlugin.sendCommand("CONNECT " + rowMac[i]);
  return false;
}

void btTouchToScreen(uint16_t& x, uint16_t& y) {
  // Panel and touch agree when both flips match (defaults); otherwise one of them is turned 180 degrees.
  if (config.store.flipscreen != config.store.fliptouch) {
    x = x < DSP_WIDTH ? DSP_WIDTH - 1 - x : 0;
    y = y < DSP_HEIGHT ? DSP_HEIGHT - 1 - y : 0;
  }
}

bool btBadgeHit(uint16_t x, uint16_t y) {               // a bit larger than the badge itself
  PlayModeConfig c = getplayModeConf();
  return x + 25 >= c.widget.left && y <= c.widget.top + c.dimension / 2 + 25;
}
#endif
