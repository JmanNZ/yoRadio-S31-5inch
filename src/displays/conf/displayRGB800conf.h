/*************************************************************************************
    RGB800 – 800x480 (Guition JC8048F550C_I, ESP32-S31)

    Every layout (0 Default, 1 Streamline, 2 Boombox, 3 Studio) is the tuned NV3041A
    480x272 layout scaled: X by 800/480 (SX), Y by 480/272 (SY). Fonts are the same roles at
    ~1.7x (fonts/rgb800, mapped in yo_freefonts.h); clock uses the 56pt set (dsfont70.h).
    Textsize values are font LEVELS, not pixels, so they are not scaled.
*************************************************************************************/

#ifndef displayRGB800conf_h
#define displayRGB800conf_h

#include "../../core/config.h"
#include "../modernui.h"      // modernUI(): BoomBox + background picture = the mockup layout

#define SX(v)           ((uint16_t)((v) * 5 / 3))      // 480 -> 800
#define SY(v)           ((uint16_t)((v) * 30 / 17))    // 272 -> 480

#define DSP_WIDTH       800
#define DSP_HEIGHT      480
#define TFT_FRAMEWDT    SX(10)
#define MAX_WIDTH       DSP_WIDTH-TFT_FRAMEWDT*2

#if BITRATE_FULL
  #define TITLE_FIX SX(44)
#else
  #define TITLE_FIX 0
#endif
#define bootLogoTop     SY(60)

#ifndef BATTERY_OFF
  #define BatX      SX(325)
  #define BatY      DSP_HEIGHT-SY(38)
  #define BatFS     2
  #define ProcX     SX(375)
  #define ProcY     DSP_HEIGHT-SY(38)
  #define ProcFS    2
  #define VoltX     SX(230)
  #define VoltY     DSP_HEIGHT-SY(38)
  #define VoltFS    2
#endif

/* SCROLLS */
const ScrollConfig metaConf     PROGMEM = {{ TFT_FRAMEWDT+SX(53), SY(2), 4, WA_CENTER }, 140, true,  MAX_WIDTH-SX(112), 5000, SX(7), 40 };
// artist / song: bigger in the modern look (artist bold 24, song bold 27)
inline ScrollConfig gettitle1Conf() {
  if (modernUI()) return {{ TFT_FRAMEWDT, 64, 3, WA_CENTER }, 140, true, MAX_WIDTH, 5000, SX(7), 40 };
  return {{ TFT_FRAMEWDT, SY(35), 2, WA_CENTER }, 140, true,  MAX_WIDTH, 5000, SX(7), 40 };
}
inline ScrollConfig gettitle2Conf() {
  if (modernUI()) return {{ TFT_FRAMEWDT, 97, 4, WA_CENTER }, 140, false, MAX_WIDTH, 5000, SX(7), 40 };
  return {{ TFT_FRAMEWDT, SY(56), 1, WA_CENTER }, 140, false, MAX_WIDTH, 5000, SX(7), 40 };
}
#define title1Conf gettitle1Conf()
#define title2Conf gettitle2Conf()
// Playlist (long-press): font level 7 = DejaVuSans26 + 20 px padding -> ~61 px rows, 7 visible
const ScrollConfig playlistConf PROGMEM = {{ TFT_FRAMEWDT, SY(146), 7, WA_LEFT }, 140, true,  MAX_WIDTH, 1000, SX(7), 40 };
#define PL_ITEM_PAD     20
#define PL_CUR_OFFSET   (PL_ITEM_PAD / 2)   // centre the highlighted (scrolling) row like the others
#define PL_BG_SHIFT     0
const ScrollConfig apTitleConf  PROGMEM = {{ TFT_FRAMEWDT, TFT_FRAMEWDT, 4, WA_CENTER }, 140, false, MAX_WIDTH, 0, SX(7), 40 };
const ScrollConfig apSettConf   PROGMEM = {{ TFT_FRAMEWDT, DSP_HEIGHT-TFT_FRAMEWDT-SY(16), 5, WA_LEFT }, 140, false, MAX_WIDTH, 0, SX(7), 40 };
// modern: 5 px higher, clear of the clock frame at 168
inline ScrollConfig getweatherConf() {
  return {{ SX(10), (uint16_t)(modernUI() ? SY(80) - 5 : SY(80)), 1, WA_CENTER }, 140, false, MAX_WIDTH+SX(20), 0, SX(3), 60 };
}
#define weatherConf getweatherConf()

/* BACKGROUNDS */
const FillConfig metaBGConf     PROGMEM = {{ 0, 0, 0, WA_LEFT }, DSP_WIDTH, SY(30), false };
const FillConfig metaBGConfLine PROGMEM = {{ SX(3), SY(29), 0, WA_CENTER }, DSP_WIDTH - SX(6), 2, true };
const FillConfig metaBGConfInv  PROGMEM = {{ 0, SY(30), 0, WA_LEFT }, DSP_WIDTH, SY(2), false };
const FillConfig volbarConf     PROGMEM = {{ TFT_FRAMEWDT, DSP_HEIGHT-TFT_FRAMEWDT-SY(8), 0, WA_LEFT }, MAX_WIDTH, SY(8), true };
const FillConfig playlBGConf    PROGMEM = {{ 0, SY(138), 0, WA_LEFT }, DSP_WIDTH, SY(36), false };
const FillConfig heapbarConf    PROGMEM = {{ 0, DSP_HEIGHT-SY(2), 0, WA_LEFT }, DSP_WIDTH, SY(2), false };

/* WIDGETS */
const WidgetConfig bootstrConf  PROGMEM = { 0, SY(243), 5, WA_CENTER };
const WidgetConfig bitrateConf  PROGMEM = { SX(6), SY(62), 2, WA_RIGHT };
// footer: inside the status bar (with icons) in the modern look
inline WidgetConfig getvoltxtConf() { return modernUI() ? WidgetConfig{ 350, 368, 5, WA_LEFT } : WidgetConfig{ 0, DSP_HEIGHT-SY(38), 5, WA_CENTER }; }
inline WidgetConfig getiptxtConf()  { return modernUI() ? WidgetConfig{ 56, 371, 5, WA_LEFT } : WidgetConfig{ TFT_FRAMEWDT, DSP_HEIGHT-SY(38), 5, WA_LEFT }; }
inline WidgetConfig getrssiConf()   { return modernUI() ? WidgetConfig{ 24, 371, 5, WA_RIGHT } : WidgetConfig{ TFT_FRAMEWDT, DSP_HEIGHT-SY(38), 5, WA_RIGHT }; }
#define voltxtConf getvoltxtConf()
#define iptxtConf  getiptxtConf()
#define rssiConf   getrssiConf()
const WidgetConfig numConf      PROGMEM = { 0, SY(170), 1, WA_CENTER };
const WidgetConfig apNameConf   PROGMEM = { TFT_FRAMEWDT, SY(88), 3, WA_CENTER };
const WidgetConfig apName2Conf  PROGMEM = { TFT_FRAMEWDT, SY(120), 3, WA_CENTER };
const WidgetConfig apPassConf   PROGMEM = { TFT_FRAMEWDT, SY(173), 3, WA_CENTER };
const WidgetConfig apPass2Conf  PROGMEM = { TFT_FRAMEWDT, SY(205), 3, WA_CENTER };
const WidgetConfig bootWdtConf  PROGMEM = { 0, SY(216), 1, WA_CENTER };
const ProgressConfig bootPrgConf PROGMEM = { 90, SX(14), SX(4) };

/* BITRATE */
inline BitrateConfig getfullbitrateConf() {
  switch (config.store.vuLayout) {
    case 2: if (modernUI()) return {{ 684, 262, 2, WA_LEFT }, 50 };   // modern: under TTS/FADE, inside the right column
            return {{ 672, 295, 2, WA_LEFT }, 56 };
    case 1: case 3: return {{ 672, 295, 2, WA_LEFT }, 56 };   // under TTS/FADE: the left side belongs to the album cover
    default: return {{ DSP_WIDTH-TFT_FRAMEWDT-SX(70), SY(108), 2, WA_RIGHT }, SX(38) };
  }
}

/* STATION NUMBER (outline box, left of the meta bar) */
inline StationNumConfig getstationNumConf() {
  if (modernUI()) return {{ 12, 5, 2, WA_LEFT }, 100 };     // 100 x 50 rounded box
  return {{ SX(3), SY(2), 2, WA_LEFT }, SX(52) };
}

/* PLAY MODE (filled box, right of the meta bar) */
inline PlayModeConfig getplayModeConf() {
  if (modernUI()) return {{ DSP_WIDTH - 12 - 100, 5, 2, WA_LEFT }, 100 };
  return {{ DSP_WIDTH - SX(3) - SX(52), SY(2), 2, WA_LEFT }, SX(52) };
}

/* VU: bar thickness/gap/count come from the store (web UI), defaults in defaults.h */
inline VUBandsConfig getbandsConf() {
  switch (config.store.vuLayout) {
    case 1: return { SX(220), config.store.vuBarHeightStr, SX(20), config.store.vuBarGapStr, config.store.vuBarCountStr, config.store.vuFadeSpeedStr };
    case 2: if (modernUI())                       // modern: 329..357, clear of the status bar frame at 362
              return { SX(220), (uint16_t)min<int>(config.store.vuBarHeightBbx, 28), SX(20), config.store.vuBarGapBbx, config.store.vuBarCountBbx, config.store.vuFadeSpeedBbx };
            return { SX(220), config.store.vuBarHeightBbx, SX(20), config.store.vuBarGapBbx, config.store.vuBarCountBbx, config.store.vuFadeSpeedBbx };
    case 3: return { SX(460), config.store.vuBarHeightStd, config.store.vuBarGapStd, 5, config.store.vuBarCountStd, config.store.vuFadeSpeedStd };
    default: return { config.store.vuBarHeightDef, 200, SX(6), config.store.vuBarGapDef, config.store.vuBarCountDef, config.store.vuFadeSpeedDef };
  }
}
inline WidgetConfig getvuConf() {
  switch (config.store.vuLayout) {
    case 2: if (modernUI()) return { TFT_FRAMEWDT, 329, 1, WA_CENTER };   // between the date and the status bar
            return { TFT_FRAMEWDT, DSP_HEIGHT - SY(70), 1, WA_CENTER };
    case 1: case 3: return { TFT_FRAMEWDT, DSP_HEIGHT - SY(70), 1, WA_CENTER };
    default: return { TFT_FRAMEWDT, SY(110), 1, WA_LEFT };
  }
}

/* Clock position: distance of its right edge from the right side of the screen, and the bottom of the digits.
   The date follows it. Digits are 102 px tall (fonts/dsfont_rgb800.h, tools/scale_clockfonts.py 1.45). */
#define CLOCK_R         138      // Streamline, BoomBox, Studio
#define CLOCK_Y         298
#define CLOCK_R_DEF     146      // Default
#define CLOCK_Y_DEF     338

/* CLOCK (Default layout: clock moved up and date 5 below it as in Boombox; the scaled
   480x272 values put the date on top of the clock). Default VU height 200 (scaled 238 hit the IP row). */
#define CLOCK_Y_MOD     280      // modern look: inside the clock frame (168..288)
inline WidgetConfig getclockConf() {
  if (modernUI()) return { CLOCK_R, CLOCK_Y_MOD, 70, WA_RIGHT };
  switch (config.store.vuLayout) {
    case 1: case 2: case 3: return { CLOCK_R, CLOCK_Y, 70, WA_RIGHT };
    default: return { CLOCK_R_DEF, CLOCK_Y_DEF, 70, WA_RIGHT };
  }
}

/* WEATHER ICON */
inline WidgetConfig getWeatherIconConf() {
  if (modernUI()) return { 48, 191, 2, WA_LEFT };
  switch (config.store.vuLayout) {
    case 1: case 2: case 3: return { TFT_FRAMEWDT+SX(8), SY(102), 2, WA_LEFT };
    default: return { DSP_WIDTH-TFT_FRAMEWDT-SX(65), SY(156), 2, WA_RIGHT };
  }
}

/* DATE */
static constexpr ScrollConfig kDateBase = {
  { CLOCK_R_DEF, CLOCK_Y_DEF + 8, 1, WA_RIGHT }, 128, false, 460, 5000, 1, 50 };
static inline uint16_t dateTopByLayout(uint8_t ly) {
  switch (ly) { case 1: case 2: case 3: return CLOCK_Y + 10; default: return CLOCK_Y_DEF + 8; }
}
static inline uint16_t dateLeftByLayout(uint8_t ly) {
  switch (ly) { case 1: case 2: case 3: return CLOCK_R; default: return CLOCK_R_DEF; }
}
inline ScrollConfig getDateConf(uint8_t ly) {
  if (ly == 2 && modernUI())                               // centred between the two decoration lines
    return {{ 270, 290, 1, WA_CENTER }, 128, false, 260, 5000, 1, 50 };
  ScrollConfig c = kDateBase;
  c.widget.top  = dateTopByLayout(ly);
  c.widget.left = dateLeftByLayout(ly);
  return c;
}
inline ScrollConfig getDateConf() { return getDateConf(config.store.vuLayout); }

const char numtxtFmt[] PROGMEM = "%d";
#define rssiFmt (modernUI() ? "%d dBm" : "WiFi %ddBm")    // modern: the wifi icon says "WiFi"
const char  iptxtFmt[] PROGMEM = "IP: %s";
const char voltxtFmt[] PROGMEM = "Vol: %d%%";
const char bitrateFmt[] PROGMEM = "%d kBs";

/* SCREENSAVER MOVES */
inline MoveConfig getclockMove() {
  if (modernUI()) return { CLOCK_R, CLOCK_Y_MOD, -1 };
  switch (config.store.vuLayout) {
    case 1: case 2: case 3: return { CLOCK_R, CLOCK_Y, -1 };
    default: return { CLOCK_R_DEF, CLOCK_Y_DEF, -1 };
  }
}
inline MoveConfig getdateMove() {
  const ScrollConfig& dc = getDateConf();
  const auto cc = getclockConf(); const auto cm = getclockMove();
  MoveConfig m;
  m.x = (uint16_t)((int16_t)dc.widget.left + (int16_t)cm.x - (int16_t)cc.left);
  m.y = (uint16_t)((int16_t)dc.widget.top  + (int16_t)cm.y - (int16_t)cc.top);
  m.width = dc.width;
  return m;
}
const MoveConfig weatherMove   PROGMEM = { TFT_FRAMEWDT, SY(80), MAX_WIDTH };
const MoveConfig weatherMoveVU PROGMEM = { TFT_FRAMEWDT, SY(80), MAX_WIDTH };

/* STATUS WIDGETS (idx 0=SPEECH/TTS, 1=BLFADE, 2=LSTRIP) */
inline StatusWidgetConfig getstatusConf(uint8_t idx) {
  const uint16_t W  = SX(55);
  const uint16_t H  = SY(18);
  const uint8_t  TS = 6;

  if (modernUI()) return {{ 684, (uint16_t)(176 + idx * 42), TS, WA_LEFT }, 100, 34 };
  if (config.store.vuLayout == 0) {
    uint16_t rightEdge = DSP_WIDTH - TFT_FRAMEWDT - SX(175);
    uint16_t left = (uint16_t)(rightEdge - (uint16_t)((2 - idx) * (W + SX(20))));
    return {{ left, SY(108), TS, WA_LEFT }, W, H };
  } else {
    uint16_t baseTop = dateTopByLayout(config.store.vuLayout);
    uint16_t top = (uint16_t)(baseTop - (uint16_t)((3 - idx) * (H + SY(10))));
    return {{ (uint16_t)(DSP_WIDTH - TFT_FRAMEWDT - W), (uint16_t)(top + SY(20)), TS, WA_LEFT }, W, H };
  }
}

#endif
