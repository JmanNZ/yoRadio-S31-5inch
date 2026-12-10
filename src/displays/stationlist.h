#pragma once
// yoRadio-S31: full-screen station list (opened by tapping the station number, top left of the player).
#include "btscreen.h"
#ifdef USE_BT_BRIDGE_PLUGIN
#define STATION_LIST
#define STLIST_PREV 0x7FFF0000                     // BTTAP payloads for a swipe (a tap is x << 16 | y)
#define STLIST_NEXT 0x7FFF0001

void stListChanged();                              // playlist was re-indexed (any task)
bool stListHit(uint16_t x, uint16_t y);            // tap on the station number of the player screen? (any task)

// display task only
void stListOpen();                                 // screen was just cleared: draw everything
void stListLoop();
void stListInvalidate();                           // something may have drawn over us
bool stListTap(int payload);                       // true = close
void stListLogos();                                // new logos in the cache: redraw the rows
#endif
