#pragma once
// Minimal ES8389 codec init for yoRadio (Guition JC8048F550C_I onboard audio).
// DAC only, codec is I2S slave, no MCLK (clock from BCLK), fixed 48 kHz / 32-bit slots
// (yoRadio's Audio resamples everything to 48 kHz via setOutput48KHz(true)).
// Register sequence from Espressif esp_codec_dev es8389.c (esp-adf master, 2026-12).
#include <stdint.h>
#include <Arduino.h>

bool es8389_init(int sda, int scl, int pa_pin);   // true if the codec answered on I2C
void es8389_set_dac_volume(uint8_t reg);          // 0 = -95.5 dB, 191 = 0 dB, 255 = +32 dB (0.5 dB steps)
void es8389_amp(bool on);
void es8389_set_bt_mute(bool mute);               // BT speaker playing: onboard amp off
String es8389_cli(const char *args);              // telnet "es ..." commands
