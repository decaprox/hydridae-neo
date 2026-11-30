// Minimal OSC message for HydridaeLink: int32 (i), int64 (h), float32 (f), float64 (d),
// string (s), true/false (T/F), nil (N). Depends only on Arduino.h (String).
#pragma once

#include <Arduino.h>

#include <vector>

struct OscArg {
  char type = 'N';  // i h f d s T F N
  int64_t i = 0;
  double f = 0;
  String s;
};

class OscMessage {
 public:
  String address;
  std::vector<OscArg> args;

  explicit OscMessage(const String& addr = "") : address(addr) {}

  // int and long are both provided: int32_t is `int` or `long` depending on the core version.
  OscMessage& add(int v) { return addInt(v); }
  OscMessage& add(long v) { return addInt(v); }
  OscMessage& add(float v);
  OscMessage& add(double v);
  OscMessage& add(bool v);
  OscMessage& add(const char* v);
  OscMessage& add(const String& v) { return add(v.c_str()); }
  OscMessage& addInt(int64_t v);  // int32 on the wire if it fits, else int64

  size_t size() const { return args.size(); }
  // Numeric value of argument n (ints and floats both work), 0 if missing.
  double getNumber(size_t n) const;
  float getFloat(size_t n) const { return static_cast<float>(getNumber(n)); }
  int32_t getInt(size_t n) const { return static_cast<int32_t>(getNumber(n)); }
  bool getBool(size_t n) const;
  String getString(size_t n) const;

  // Encodes into buf; returns the length, 0 if it does not fit.
  size_t encode(uint8_t* buf, size_t cap) const;
  // Decodes a single message (bundles are not supported); false on malformed input.
  bool decode(const uint8_t* buf, size_t len);
};
