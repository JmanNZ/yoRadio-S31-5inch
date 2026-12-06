#pragma once
// Album cover of the current song in place of the weather icon (looked up by artist + title at Apple's
// public iTunes search, decoded by the S31's hardware JPEG decoder). Enable with #define ALBUM_ART.
#include "../../core/options.h"
#ifdef ALBUM_ART
#include <stdint.h>

struct CoverBox { int16_t x, y, px; };        // px: multiple of 16 (JPEG blocks)
CoverBox albumArtBox();                        // depends on the selected layout

// Display task only:
void albumArtSet(int n);                       // COVERART request: 0 = none, 1/2 = buffer
const uint16_t* albumArtPixels(int px);        // RGB565 px*px, or nullptr when there is no cover

// Full-height cover (displays/bigart.cpp)
#define ALBUM_ART_BIG 480
void albumArtBig(bool open);                   // the large picture is only downloaded while it is open
const uint16_t* albumArtBigPixels();           // nullptr = not there (yet)
uint32_t albumArtKey();                        // changes with the picture, 0 = no cover
bool albumArtHit(uint16_t x, uint16_t y);      // tap on the cover of the player screen? (any task)
void albumArtRefresh();                        // after the on/off setting changed (any task)
void albumArtPluginInit();
#endif
