// Host stand-in for WiFiUDP (type checking only): same signatures as the ESP32 core.
#pragma once
#include "Arduino.h"
class WiFiUDP {
 public:
  uint8_t begin(uint16_t) { return 1; }
  int parsePacket() { return 0; }
  int read(uint8_t*, size_t) { return 0; }
  int beginPacket(IPAddress, uint16_t) { return 1; }
  size_t write(const uint8_t*, size_t n) { return n; }
  int endPacket() { return 1; }
};
