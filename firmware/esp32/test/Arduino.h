// Host-side stand-in for the parts of Arduino.h that OscMessage uses (tests only).
#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

class String {
 public:
  String() = default;
  String(const char* s) : s_(s ? s : "") {}
  String(const std::string& s) : s_(s) {}
  explicit String(long v) : s_(std::to_string(v)) {}
  String(double v, int decimals) {
    char b[64];
    snprintf(b, sizeof b, "%.*f", decimals, v);
    s_ = b;
  }
  size_t length() const { return s_.size(); }
  const char* c_str() const { return s_.c_str(); }
  char operator[](size_t i) const { return s_[i]; }
  String& operator+=(char c) { s_ += c; return *this; }
  String& operator+=(const String& o) { s_ += o.s_; return *this; }
  friend String operator+(const String& a, const String& b) { return String(a.s_ + b.s_); }
  bool operator==(const String& o) const { return s_ == o.s_; }
  bool startsWith(const String& p) const { return s_.rfind(p.s_, 0) == 0; }
  String substring(size_t from) const { return String(s_.substr(from)); }
  float toFloat() const { return strtof(s_.c_str(), nullptr); }

 private:
  std::string s_;
};

inline unsigned long millis() { return 0; }

class IPAddress {
 public:
  IPAddress() = default;
  IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) : v_{a, b, c, d} {}

 private:
  uint8_t v_[4] = {0, 0, 0, 0};
};
