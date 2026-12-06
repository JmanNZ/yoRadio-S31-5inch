#pragma once
// Flight recorder for "it went slow / got stuck": http://<radio>/get?health=1
#include <Arduino.h>
enum { HEALTH_MAIN, HEALTH_DISPLAY, HEALTH_COUNT };
void   healthTick(uint8_t loop);      // call once per pass of each loop
void   healthEvent(const char* what); // remembered with a timestamp
void   healthAudio();                 // call for every block of audio sent to I2S
String healthJson();
