// Host stand-in for ESPmDNS (type checking only): ESP32 core 3.x signatures.
#pragma once
#include "Arduino.h"
#define ESP_ARDUINO_VERSION_MAJOR 3
class MDNSResponder {
 public:
  bool begin(const char*) { return true; }
  bool addService(const char*, const char*, uint16_t) { return true; }
  bool addServiceTxt(const char*, const char*, const char*, const char*) { return true; }
  int queryService(const char*, const char*) { return 0; }
  IPAddress address(int) { return IPAddress(); }
  uint16_t port(int) { return 0; }
};
inline MDNSResponder MDNS;
