#if TS_MODEL==TS_MODEL_GT911
#include "Arduino.h"
#include "TAMC_GT911.h"
#include <Wire.h>

TAMC_GT911::TAMC_GT911(uint8_t _sda, uint8_t _scl, uint8_t _int, uint8_t _rst, uint16_t _width, uint16_t _height) :
  pinSda(_sda), pinScl(_scl), pinInt(_int), pinRst(_rst), width(_width), height(_height) {

}

bool TAMC_GT911::probe(uint8_t a) {
  uint8_t id[4] = {0};
  uint8_t old = addr;
  addr = a;
  Wire.beginTransmission(addr);
  if (Wire.endTransmission() != 0) { addr = old; return false; }
  readBlockData(id, 0x8140, 4);                   // product ID, ASCII "911"
  if (id[0] == '9' && id[1] == '1' && id[2] == '1') return true;
  addr = old;
  return false;
}

void TAMC_GT911::begin(uint8_t _addr) {
  addr = _addr;
  // Global touch objektum (I2C-t main.cpp --> setup() initial.)
  //Wire.begin(pinSda, pinScl);
  if (pinInt == 255 && pinRst == 255) {           // yoRadio-S31: INT/RST not wired (JC8048F550)
    passive = true;
    if (!probe(GT911_ADDR1) && !probe(GT911_ADDR2)) {
      log_e("[GT911] no GT911 (product id \"911\") at 0x5D or 0x14");
      return;
    }
    readBlockData(configBuf, GT911_CONFIG_START, GT911_CONFIG_SIZE);
    nativeW = configBuf[GT911_X_OUTPUT_MAX_LOW - GT911_CONFIG_START] | (configBuf[GT911_X_OUTPUT_MAX_HIGH - GT911_CONFIG_START] << 8);
    nativeH = configBuf[GT911_Y_OUTPUT_MAX_LOW - GT911_CONFIG_START] | (configBuf[GT911_Y_OUTPUT_MAX_HIGH - GT911_CONFIG_START] << 8);
    log_i("[GT911] found at 0x%02X, native %ux%u, config v%u (not rewritten)", addr, nativeW, nativeH, configBuf[0]);
    return;
  }
  reset();
}
void TAMC_GT911::reset() {
  pinMode(pinInt, OUTPUT);
  pinMode(pinRst, OUTPUT);
  digitalWrite(pinInt, 0);
  digitalWrite(pinRst, 0);
  delay(10);
  digitalWrite(pinInt, addr==GT911_ADDR2);
  delay(1);
  digitalWrite(pinRst, 1);
  delay(5);
  digitalWrite(pinInt, 0);
  delay(50);
  pinMode(pinInt, INPUT);
  delay(50);
  readBlockData(configBuf, GT911_CONFIG_START, GT911_CONFIG_SIZE);
  setResolution(width, height);
}
void TAMC_GT911::calculateChecksum() {
  uint8_t checksum = 0;
  for (uint8_t i=0; i<GT911_CONFIG_SIZE; i++) {
    checksum += configBuf[i];
  }
  checksum = (~checksum) + 1;
  configBuf[GT911_CONFIG_CHKSUM - GT911_CONFIG_START] = checksum;
}

void TAMC_GT911::reflashConfig() {
  calculateChecksum();
  writeByteData(GT911_CONFIG_CHKSUM, configBuf[GT911_CONFIG_CHKSUM-GT911_CONFIG_START]);
  writeByteData(GT911_CONFIG_FRESH, 1);
}
void TAMC_GT911::setRotation(uint8_t rot) {
  rotation = rot;
}
void TAMC_GT911::setResolution(uint16_t _width, uint16_t _height) {
  if (passive) {                                  // keep the panel's tuned config; scale in readPoint()
    width = _width;
    height = _height;
    return;
  }
  configBuf[GT911_X_OUTPUT_MAX_LOW - GT911_CONFIG_START] = lowByte(_width);
  configBuf[GT911_X_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = highByte(_width);
  configBuf[GT911_Y_OUTPUT_MAX_LOW - GT911_CONFIG_START] = lowByte(_height);
  configBuf[GT911_Y_OUTPUT_MAX_HIGH - GT911_CONFIG_START] = highByte(_height);
  reflashConfig();
}

void TAMC_GT911::read(void) {
  uint8_t data[7];

  uint8_t pointInfo = readByteData(GT911_POINT_INFO);
  uint8_t bufferStatus = pointInfo >> 7 & 1;
  uint8_t n = pointInfo & 0xF;
  // yoRadio-S31: a failed I2C read returns 0xFF = "ready, 15 touches" -> phantom touches, and
  // 15 > points[5] overran the array. Only trust a ready buffer with a sane count; otherwise
  // keep the previous state and don't ack.
  if (bufferStatus == 0) return;                       // no new data yet
  if (pointInfo == 0xFF || n > 5) {                    // bus glitch / garbage
    writeByteData(GT911_POINT_INFO, 0);
    return;
  }
  isLargeDetect = pointInfo >> 6 & 1;
  touches = n;
  isTouched = touches > 0;
  for (uint8_t i=0; i<touches; i++) {
    readBlockData(data, GT911_POINT_1 + i * 8, 7);
    points[i] = readPoint(data);
  }
  writeByteData(GT911_POINT_INFO, 0);
}
TP_Point TAMC_GT911::readPoint(uint8_t *data) {
  uint16_t temp;
  uint8_t id = data[0];
  uint16_t x = data[1] + (data[2] << 8);
  uint16_t y = data[3] + (data[4] << 8);
  uint16_t size = data[5] + (data[6] << 8);
  if (passive && nativeW && nativeH && width && height && (nativeW != width || nativeH != height)) {
    x = (uint32_t)x * width / nativeW;
    y = (uint32_t)y * height / nativeH;
  }
  switch (rotation){
    case ROTATION_NORMAL:
      x = width - x;
      y = height - y;
      break;
    case ROTATION_LEFT:
      temp = x;
      x = width - y;
      y = temp;
      break;
    case ROTATION_INVERTED:
      x = x;
      y = y;
      break;
    case ROTATION_RIGHT:
      temp = x;
      x = y;
      y = height - temp;
      break;
    default:
      break;
  }
  return TP_Point(id, x, y, size);
}
void TAMC_GT911::writeByteData(uint16_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  Wire.write(val);
  Wire.endTransmission();
}
uint8_t TAMC_GT911::readByteData(uint16_t reg) {
  uint8_t x;
  Wire.beginTransmission(addr);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  Wire.endTransmission();
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return 0xFF;   // caller treats 0xFF as invalid
  x = Wire.read();
  return x;
}
void TAMC_GT911::writeBlockData(uint16_t reg, uint8_t *val, uint8_t size) {
  Wire.beginTransmission(addr);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  for (uint8_t i=0; i<size; i++) {
    Wire.write(val[i]);
  }
  Wire.endTransmission();
}
void TAMC_GT911::readBlockData(uint8_t *buf, uint16_t reg, uint8_t size) {
  Wire.beginTransmission(addr);
  Wire.write(highByte(reg));
  Wire.write(lowByte(reg));
  Wire.endTransmission();
  uint8_t got = Wire.requestFrom(addr, size);
  for (uint8_t i=0; i<size; i++) {
    buf[i] = (i < got) ? Wire.read() : 0;
  }
}
TP_Point::TP_Point(void) {
  id = x = y = size = 0;
}
TP_Point::TP_Point(uint8_t _id, uint16_t _x, uint16_t _y, uint16_t _size) {
  id = _id;
  x = _x;
  y = _y;
  size = _size;
}
bool TP_Point::operator==(TP_Point point) {
  return ((point.x == x) && (point.y == y) && (point.size == size));
}
bool TP_Point::operator!=(TP_Point point) {
  return ((point.x != x) || (point.y != y) || (point.size != size));
}
#endif
