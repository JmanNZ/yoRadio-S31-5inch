#pragma once
// yoRadio-S31: Bluetooth screen on the LCD (opened by tapping the BT badge, top right of the player).
#include "../core/options.h"
#include "../plugins/btbridge/btbridge.h"
#ifdef USE_BT_BRIDGE_PLUGIN
#include <stdint.h>
#include <Adafruit_GFX.h>

String yoFit(const GFXfont* f, String s, int w);  // shorten with "..." to w pixels

// touch task side
void btTouchToScreen(uint16_t& x, uint16_t& y);   // touch coordinates -> displayed coordinates
bool btBadgeHit(uint16_t x, uint16_t y);          // tap on the BT badge of the player screen?

// display task side
void btScreenOpen();                              // screen was just cleared: draw everything
void btScreenLoop();                              // redraw what changed
void btScreenInvalidate();                        // something may have drawn over us
bool btScreenTap(uint16_t x, uint16_t y);         // true = close (BACK)
#endif
