#pragma once
// Web pages served from PSRAM. Looking a file up in the 3.5 MB SPIFFS takes 0.1-0.4 s of solid CPU, and the static file
// handler did several lookups for EVERY request (even for files that don't exist): loading the page froze the screen and
// could trip the task watchdog (reboot).
#include <Arduino.h>
class AsyncWebServer;
bool webCacheBegin(AsyncWebServer& server);   // false = nothing loaded, use SPIFFS directly
void webCacheRefresh(const String& path);     // a file under /www was (re)written
