#pragma once
// yoRadio-S31: the board's microSD slot (SPI mode on the SDMMC slot pins, see sdstore.cpp) as a cache
// for station logos and similar. Separate from sdmanager (yoRadio's SPI SD playback mode, unused here).
// Optional: everything works without a card.
#include <Arduino.h>

bool sdStoreBegin();                 // mount at /sdcard (boot); false = no card
bool sdStoreReady();
String sdStoreInfo(bool used = true); // for /get?health=1, e.g. "SDHC 29.7 GB, 12 MB used, 40000 kHz" or "none"

// Mounted at boot (main.cpp). /get?sd=mount | end asks again / unmounts, sdStoreLoop() (main loop) does it.
void sdStoreRequest(int r);          // 1 = mount, 2 = end
void sdStoreLoop();
void sdStoreFault(const char* what);
// Card test (background task, while the radio plays): writes N files of known pseudo-random content to /sdtest,
// reads them back, compares, deletes them, and checks the root directory for garbage names.
String sdStoreTest(int files);       // starts it; returns "started" or why not
String sdStoreTestResult();          // progress / final report  // a card operation hung: stop using the card, try to remount later (any task)
