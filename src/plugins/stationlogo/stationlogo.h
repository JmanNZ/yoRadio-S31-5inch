#pragma once
// yoRadio-S31: station logos. Looked up at radio-browser.info (by stream URL, then by name), cached on the
// SD card in /logos/.cache as ready-to-draw RGB565 + alpha. A picture you put in /logos named after the
// station (e.g. "/logos/Brian FM.png" or ".jpg") is used instead of the lookup.
// The playing station's logo replaces the station number (player screen, top left); the station list
// shows the logos that are in the cache, and a slow background pass fills the cache for the playlist.
#include "../../core/options.h"
#if DSP_MODEL==DSP_RGB800
#include <stdint.h>
#include <stddef.h>

struct LogoImg { uint16_t w = 0, h = 0; const uint16_t* rgb = nullptr; const uint8_t* a = nullptr; };

// Sizes (the box the logo is fitted into, aspect kept)
static constexpr int LOGO_LIST_W = 56, LOGO_LIST_H = 40;    // station list row
static constexpr int LOGO_HEAD_W = 88, LOGO_HEAD_H = 40;    // player screen, top left (in the station number badge)
static constexpr int LOGO_BIG_W = 280, LOGO_BIG_H = 120;    // full-screen album cover, above the station name

// Display task: the playing station's logo (LOGO_HEAD size), or nullptr. key changes with the picture.
const LogoImg* stationLogoMain();
uint32_t stationLogoKey();
const LogoImg* stationLogoBig();               // same logo, LOGO_BIG size (made from the original picture), or nullptr

// Any task: a cached logo for the station list (no network). buf: LOGO_LIST_W*LOGO_LIST_H*3 bytes.
bool stationLogoList(const char* name, uint8_t* buf, LogoImg& out);

void stationLogoClear();                       // forget all downloaded logos and look them up again (any task)
class AsyncWebServerRequest;
class String;
void stationLogoUpload(AsyncWebServerRequest* req, const String& filename, size_t index, uint8_t* data, size_t len, bool final);
bool stationLogoUploadOk();                    // the last upload was saved
void stationLogoForget(const char* name, const char* url);   // delete this station's logo (own picture too), look it up again
bool stationLogoFile(const char* name, uint8_t* buf, size_t cap, size_t& len);   // its cached .lgo (web page preview)
void stationLogoPluginInit();
#endif
