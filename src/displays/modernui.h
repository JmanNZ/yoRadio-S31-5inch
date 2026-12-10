#pragma once
// yoRadio-S31: "modern" look from the user's mockups (MainScreen.jpeg / StationList.jpeg).
// Active on the BoomBox VU layout when the background picture is available.
#include <stdint.h>

namespace mui {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
constexpr uint16_t PANEL  = rgb(26, 40, 66);      // glass box fill
constexpr uint16_t EDGE   = rgb(52, 76, 112);     // its border
constexpr uint16_t GREEN  = rgb(140, 255, 30);    // accent (badges, playing station)
constexpr uint16_t GREEN2 = rgb(40, 110, 10);
constexpr uint16_t CYAN   = rgb(60, 190, 255);
constexpr uint16_t WHITE  = rgb(235, 242, 255);
constexpr uint16_t DIM    = rgb(45, 58, 85);
constexpr uint16_t DISC   = rgb(8, 14, 28);       // dark fill (number box, inactive badges)
constexpr uint16_t INK    = rgb(10, 24, 4);       // text on green
}

bool modernUI();                                  // BoomBox layout + background picture
void modernPrepare();                             // the screen is about to be cleared: pick the decorations
void modernLoop();                                // display task: play/pause button icon
int  modernButtonHit(uint16_t x, uint16_t y);     // player screen button under (x,y), -1 = none (any task)
void modernButton(int b);                         // run it (touch task)
