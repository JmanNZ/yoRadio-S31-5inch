#pragma once
// yoRadio-S31: full-height album cover + station / artist / title (tap the cover on the player screen, tap again to close)
#include "btscreen.h"
#include "../plugins/albumart/albumart.h"
#if defined(ALBUM_ART) && defined(USE_BT_BRIDGE_PLUGIN)
#define BIG_ART
// display task only
void bigArtOpen();
void bigArtLoop();
void bigArtInvalidate();      // something may have drawn over us
#endif
