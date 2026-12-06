#include "options.h"
#if defined(ES8389_SDA) && defined(ES8389_SCL)

#include <Arduino.h>
#include <Wire.h>
#include "es8389.h"

#define ES8389_ADDR 0x10   // 7-bit. The Guition BSP says 0x20, but esp_codec_dev uses 8-bit addresses (0x20 >> 1)

static int s_pa = -1;

static bool wr(uint8_t reg, uint8_t val)
{
  Wire.beginTransmission(ES8389_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static uint8_t rd(uint8_t reg)
{
  Wire.beginTransmission(ES8389_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0;
  if (Wire.requestFrom((uint8_t)ES8389_ADDR, (uint8_t)1) != 1) return 0;
  return Wire.read();
}

static void upd(uint8_t reg, uint8_t mask, uint8_t val)
{
  wr(reg, (rd(reg) & ~mask) | (val & mask));
}

static volatile bool s_btMute = false;   // BT speaker active: keep the onboard amp off

void es8389_amp(bool on)
{
  if (s_pa >= 0) digitalWrite(s_pa, (on && !s_btMute) ? HIGH : LOW);
}

void es8389_set_bt_mute(bool mute)
{
  s_btMute = mute;
  es8389_amp(true);   // re-evaluate: off while muted, back on when the BT speaker goes away
}

void es8389_set_dac_volume(uint8_t reg)
{
  wr(0x46, reg);
  wr(0x47, reg);
}

static bool s_ok = false;
static int s_ratio = 64;   // internal-MCLK / LRCK used to pick the clock coefficients

// 48 kHz rows of esp_codec_dev's coeff_div[]: 04 05 06 07 08 09 0A 0F 11 21 22 26 30 41 42 43 F0 F1 16 18 19
static const uint8_t COEF48[][22] = {
  { 32, 0x00,0x45,0xA4,0xD0,0x10,0xD1,0x80,0x00,0x00,0x1F,0x7F,0xBF,0xC0,0x7F,0x7F,0x00,0x12,0x00,0x35,0x91,0x28},
  { 64, 0x00,0x51,0x04,0xC0,0x10,0xC1,0x80,0x00,0x00,0x1F,0x7F,0xBF,0xC0,0x7F,0x7F,0x00,0x12,0x00,0x35,0x91,0x28},
  {128, 0x00,0x41,0x04,0xD0,0x10,0xD1,0x80,0x00,0x00,0x1F,0x7F,0xBF,0xC0,0x7F,0x7F,0x00,0x12,0x00,0x35,0x91,0x28},
};

static bool apply_ratio(int ratio)
{
  for (auto &r : COEF48) {
    if (r[0] != (ratio & 0xFF) || (ratio > 255)) continue;
    const uint8_t *c = &r[1];
    wr(0x04, c[0]); wr(0x05, c[1]); wr(0x06, c[2]); wr(0x07, c[3]);
    wr(0x08, c[4]); wr(0x09, c[5]); wr(0x0A, c[6]);
    upd(0x0F, 0xC0, c[7]);
    wr(0x11, c[8]);
    wr(0x21, c[9]); wr(0x22, c[10]); wr(0x26, c[11]);
    upd(0x30, 0xC0, c[12]);
    wr(0x41, c[13]); wr(0x42, c[14]);
    upd(0x43, 0x81, c[15]);
    upd(0xF0, 0x73, c[16]);
    wr(0xF1, c[17]);
    wr(0x16, c[18]); wr(0x18, c[19]); wr(0x19, c[20]);
    s_ratio = ratio;
    return true;
  }
  return false;
}

static void configure()
{
  // ---- es8389_open(): master_mode=false, use_mclk=false, no_dac_ref=true
  wr(0xF3, 0x00); wr(0x00, 0x7E); wr(0xF3, 0x38);
  wr(0x24, 0x64); wr(0x25, 0x04); wr(0x45, 0x03);
  wr(0x60, 0x2A); wr(0x61, 0xC9); wr(0x62, 0x4F); wr(0x63, 0x06);
  wr(0x6B, 0x00); wr(0x6D, 0x16); wr(0x6E, 0xAA); wr(0x6F, 0x66); wr(0x70, 0x99);
  wr(0x23, 0x00); wr(0x72, 0x10); wr(0x73, 0x10);
  wr(0x10, 0xC4); wr(0x01, 0x08); wr(0xF1, 0x00);
  wr(0x12, 0x01); wr(0x13, 0x01); wr(0x14, 0x01); wr(0x15, 0x01);
  wr(0x16, 0x35); wr(0x17, 0x09); wr(0x18, 0x91); wr(0x19, 0x28);
  wr(0x1A, 0x01); wr(0x1B, 0x01); wr(0x1C, 0x11);
  wr(0x2A, 0x00);
  wr(0x20, 0x60 /*S16*/ | 0x00 /*I2S*/);
  wr(0x40, 0x60 /*S16*/ | 0x00 /*I2S*/);
  wr(0xF0, 0x01); wr(0x02, 0x00);
  wr(0x04, 0x00); wr(0x05, 0x10); wr(0x06, 0x00); wr(0x07, 0xC0);
  wr(0x08, 0x00); wr(0x09, 0xC0); wr(0x0A, 0x80); wr(0x0B, 4);
  wr(0x0C, 0x01); wr(0x0D, 0x00); wr(0x0F, 0x10);
  wr(0x21, 0x1F); wr(0x22, 0x7F); wr(0x2F, 0xC0); wr(0x30, 0xF4); wr(0x31, 0x00);
  wr(0x44, 0x00); wr(0x41, 0x7F); wr(0x42, 0x7F); wr(0x43, 0x10);
  wr(0x49, 0x0F); wr(0x4C, 0xC0);
  wr(0x00, 0x00); wr(0x03, 0xC1); wr(0x00, 0x01); wr(0x4D, 0x00);
  wr(0x26, 191); wr(0x27, 191); wr(0x28, 191);
  wr(0x46, 191); wr(0x47, 191);       // DAC 0 dB (yoRadio does volume in software)
  wr(0x48, 95 << 1);
  upd(0x01, 0x01, 0);                 // slave mode
  upd(0x02, 0xC0, 1 << 6);            // internal clock from SCLK (no MCLK)
  upd(0x02, 0x02, 0);                 // MCLK not inverted
  wr(0xF0, 0x12);                     // no DAC reference loopback
  upd(0x02, 0x01, 0);                 // SCLK not inverted

  // ---- es8389_config_sample(48000): BCLK = 48k*64 = 3.072 MHz (32-bit stereo slots) -> ratio 64
  apply_ratio(s_ratio);

  // ---- 32-bit word length (matches Audio's 32-bit I2S slots), Philips I2S
  upd(0x20, 0xE0, 0x80);
  upd(0x40, 0xE0, 0x80);
  upd(0x0C, 0xE0, 0x00);
  upd(0x20, 0x1C, 0x00);
  upd(0x40, 0x1C, 0x00);

}

static void bias_on()
{
  // ---- es8389_start() -> set_bias_on()
  wr(0x4D, 0x00);
  upd(0x69, 0x20, 0x20);
  wr(0x61, 0xD9); wr(0x64, 0x8F); wr(0x10, 0xE4);
  wr(0x00, 0x01); wr(0x03, 0xC3);
  wr(0x24, 0x6A); wr(0x25, 0x0A);

}

static void readback(const char *when)
{
  log_i("[ES8389] %s: 00=%02X 01=%02X 02=%02X 03=%02X 05=%02X 10=%02X 40=%02X 46=%02X 61=%02X 64=%02X F0=%02X F1=%02X",
        when, rd(0x00), rd(0x01), rd(0x02), rd(0x03), rd(0x05), rd(0x10), rd(0x40), rd(0x46), rd(0x61), rd(0x64),
        rd(0xF0), rd(0xF1));
}

// Audio calls audio_i2s_started() right after it enables the I2S channel. The codec runs off BCLK and
// only powers up properly once the clocks have been running for a moment (a manual "es start"
// mid-stream works, starting in the same instant as i2s_channel_enable doesn't), so a small task
// does configure + bias-on ~300 ms later, outside the audio task.
static TaskHandle_t s_task = nullptr;

static void es8389_task(void *)
{
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    vTaskDelay(pdMS_TO_TICKS(300));
    ulTaskNotifyTake(pdTRUE, 0);         // fold repeated starts (rate change + enable) into one
    configure();
    bias_on();
    delay(10);
    es8389_amp(true);
    readback("start");
  }
}

void audio_i2s_started()
{
  if (s_ok && s_task) xTaskNotifyGive(s_task);
}

// Telnet "es ..." commands for live experiments (see telnet.cpp)
String es8389_cli(const char *args)
{
  char buf[512];
  unsigned a = 0, b = 0;
  int n = 0;
  if (!s_ok) return "ES8389 not initialised\n";
  if (sscanf(args, "r %x", &a) == 1) {
    snprintf(buf, sizeof buf, "reg %02X = %02X\n", a, rd(a));
  } else if (sscanf(args, "w %x %x", &a, &b) == 2) {
    wr(a, b);
    snprintf(buf, sizeof buf, "reg %02X <- %02X, reads %02X\n", a, b, rd(a));
  } else if (sscanf(args, "ratio %d", &n) == 1) {
    snprintf(buf, sizeof buf, apply_ratio(n) ? "ratio %d applied (48 kHz)\n" : "ratio %d not in table (32/64/128)\n", n);
  } else if (sscanf(args, "bits %d", &n) == 1) {
    uint8_t v = n == 16 ? 0x60 : n == 24 ? 0x00 : 0x80;
    upd(0x20, 0xE0, v); upd(0x40, 0xE0, v);
    snprintf(buf, sizeof buf, "word length %d (40=%02X)\n", n, rd(0x40));
  } else if (sscanf(args, "amp %d", &n) == 1) {
    es8389_amp(n);
    snprintf(buf, sizeof buf, "amp GPIO%d = %d\n", s_pa, s_pa >= 0 ? digitalRead(s_pa) : -1);
  } else if (sscanf(args, "vol %x", &a) == 1) {
    es8389_set_dac_volume(a);
    snprintf(buf, sizeof buf, "DAC vol reg %02X\n", a);
  } else if (!strncmp(args, "start", 5)) {
    configure(); bias_on(); delay(10); es8389_amp(true);
    snprintf(buf, sizeof buf, "configured + bias on (ratio %d)\n", s_ratio);
  } else if (!strncmp(args, "dump", 4)) {
    String out;
    for (int base = 0; base < 0x80; base += 16) {
      snprintf(buf, sizeof buf, "%02X:", base); out += buf;
      for (int i = 0; i < 16; i++) { snprintf(buf, sizeof buf, " %02X", rd(base + i)); out += buf; }
      out += "\n";
    }
    out += "F0:";
    for (int i = 0xF0; i <= 0xFF; i++) { snprintf(buf, sizeof buf, " %02X", rd(i)); out += buf; }
    return out + "\n";
  } else {
    return "es r <reg> | es w <reg> <val> | es dump | es start | es ratio 32|64|128 | es bits 16|24|32 | es amp 0|1 | es vol <hex>\n";
  }
  return String(buf);
}

bool es8389_init(int sda, int scl, int pa_pin)
{
  s_pa = pa_pin;
  if (s_pa >= 0) {
    pinMode(s_pa, OUTPUT);
    digitalWrite(s_pa, LOW);          // amp off while configuring (avoids pops)
  }
  Wire.begin(sda, scl);               // same bus/pins as the GT911 touch
  Wire.setClock(400000);
  String found;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) found += String(" 0x") + String(a, HEX);
  }
  log_i("[ES8389] I2C scan SDA%d SCL%d:%s", sda, scl, found.length() ? found.c_str() : " (nothing)");
  Wire.beginTransmission(ES8389_ADDR);
  if (Wire.endTransmission() != 0) {
    log_e("[ES8389] not found at 0x%02X", ES8389_ADDR);
    return false;
  }
  log_i("[ES8389] chip id regs FD=%02X FE=%02X FF=%02X", rd(0xFD), rd(0xFE), rd(0xFF));

  configure();
  readback("init (no BCLK yet)");
  xTaskCreate(es8389_task, "es8389", 3072, nullptr, 2, &s_task);
  s_ok = true;
  log_i("[ES8389] configured; powers up when I2S starts. amp GPIO%d", s_pa);
  return true;
}

#endif
