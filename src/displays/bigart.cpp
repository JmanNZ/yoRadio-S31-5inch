#include "bigart.h"
#ifdef BIG_ART
#include "dspcore.h"
#include "fonts/yo_freefonts.h"
#include "../core/config.h"
#include "../plugins/stationlogo/stationlogo.h"
#include "modernui.h"
#include <esp_heap_caps.h>
#include <vector>

static uint32_t shownArt = 0, lastMs = 0;
static String   shownText;
static bool     dirty = false;

struct Block { const GFXfont* font; std::vector<String> lines; uint16_t color; int gap; };

// Word wrap; false = a word is too wide or there are too many lines. The result is always drawable (shortened with "...").
static bool wrap(const GFXfont* f, const String& s, int w, size_t maxLines, std::vector<String>& out) {
  out.clear();
  bool ok = true;
  String line;
  int pos = 0, n = s.length();
  while (pos < n) {
    int sp = s.indexOf(' ', pos);
    if (sp < 0) sp = n;
    String word = s.substring(pos, sp);
    if (word.length()) {
      String t = line.length() ? line + " " + word : word;
      if (line.length() && yoStringWidth(f, t.c_str()) > w) {
        if (out.size() + 1 == maxLines) {              // last line: put the rest here and shorten it
          out.push_back(yoFit(f, line + " " + s.substring(pos), w));
          return false;
        }
        out.push_back(yoFit(f, line, w));
        line = word;
      } else line = t;
      if (yoStringWidth(f, word.c_str()) > w) ok = false;
    }
    pos = sp + 1;
  }
  if (line.length()) out.push_back(yoFit(f, line, w));
  return ok;
}

static void add(std::vector<Block>& v, const String& s, std::initializer_list<uint8_t> fonts, int w, size_t maxLines, uint16_t color, int gap) {
  if (!s.length()) return;
  Block b;
  b.color = color;
  b.gap = v.empty() ? 0 : gap;
  for (uint8_t l : fonts) {                            // the largest font that fits
    b.font = yoScrollFont(l);
    if (wrap(b.font, s, w, maxLines, b.lines)) break;
  }
  v.push_back(b);
}

static void drawText(bool art) {
  const int x0 = art ? ALBUM_ART_BIG : 0, w = dsp.width() - x0, tw = w - 24;
  dsp.fillRect(x0, 0, w, dsp.height(), config.theme.background);
  String station = config.station.name, title = config.station.title, artist;
  if (title == station) title = "";                    // no song information
  int d = title.indexOf(" - ");
  if (d > 0) { artist = title.substring(0, d); title = title.substring(d + 3); }
  std::vector<Block> v;
  add(v, station, { 3, 2, 6 }, tw, 3, config.theme.meta, 0);
  add(v, artist,  { 4, 3, 2, 6 }, tw, 4, config.theme.title1, 48);
  add(v, title,   { 3, 1, 5 }, tw, 5, config.theme.title2, artist.length() ? 20 : 48);
  const LogoImg* logo = stationLogoBig();              // the station's logo above its name (if there is one)
  if (!logo) logo = stationLogoMain();                 // made before the big size existed: the badge size
  const int logoGap = LOGO_HEAD_H / 3;
  int h = logo ? logo->h + logoGap : 0;
  for (auto& b : v) h += b.gap + (int)b.lines.size() * yoFontHeight(b.font);
  int y = max(0, (dsp.height() - h) / 2);
  if (logo) {
    dsp.drawRGBA(x0 + (w - logo->w) / 2, y, logo->rgb, logo->a, logo->w, logo->h, mui::DISC, 225);
    y += logo->h + logoGap;
  }
  dsp.setTextSize(1);
  for (auto& b : v) {
    y += b.gap;
    dsp.setFont(b.font);
    for (auto& l : b.lines) {
      dsp.setCursor(x0 + (w - (int)yoStringWidth(b.font, l.c_str())) / 2, y + yoBaselineOffset(b.font));
      yoPrintUtf8(dsp, l.c_str(), b.color, config.theme.background, b.font);
      y += yoFontHeight(b.font);
    }
  }
  dsp.setFont();
}

static void drawArt() {
  const int N = ALBUM_ART_BIG;
  if (const uint16_t* big = albumArtBigPixels()) { dsp.drawRGBBitmap(0, 0, big, N, N); return; }
  // the sharp picture is still loading (or can't be decoded): enlarge the small one
  const int px = albumArtBox().px;
  const uint16_t* s = albumArtPixels(px);
  uint16_t* t = s ? (uint16_t*)heap_caps_malloc(N * N * 2, MALLOC_CAP_SPIRAM) : nullptr;
  if (!t) { dsp.fillRect(0, 0, N, N, config.theme.background); return; }
  for (int y = 0; y < N; y++) {
    const uint16_t* row = s + (y * px / N) * px;
    for (int x = 0; x < N; x++) t[y * N + x] = row[x * px / N];
  }
  dsp.drawRGBBitmap(0, 0, t, N, N);
  free(t);
}

static void draw(bool all) {
  uint32_t art = albumArtKey();
  String text = String(config.station.name) + "\n" + config.station.title + "\n" + String(stationLogoKey());
  bool layout = (art != 0) != (shownArt != 0);
  if (all || layout || text != shownText) drawText(art != 0);
  if (art && (all || art != shownArt)) drawArt();
  shownArt = art;
  shownText = text;
  lastMs = millis();
}

void bigArtOpen() { dirty = false; draw(true); }
void bigArtInvalidate() { dirty = true; }
void bigArtLoop() {
  if (dirty) { dirty = false; draw(true); }
  else if (millis() - lastMs > 200) draw(false);
}
#endif
