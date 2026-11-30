#include "OscMessage.h"

#include <string.h>

namespace {

size_t pad4(size_t n) { return (n + 3) & ~static_cast<size_t>(3); }

bool putBytes(uint8_t* buf, size_t cap, size_t& pos, const void* data, size_t n) {
  if (pos + n > cap) return false;
  memcpy(buf + pos, data, n);
  pos += n;
  return true;
}

// OSC string: bytes, at least one NUL, padded to 4.
bool putString(uint8_t* buf, size_t cap, size_t& pos, const char* s) {
  size_t n = strlen(s);
  size_t total = pad4(n + 1);
  if (pos + total > cap) return false;
  memcpy(buf + pos, s, n);
  memset(buf + pos + n, 0, total - n);
  pos += total;
  return true;
}

bool putBe32(uint8_t* buf, size_t cap, size_t& pos, uint32_t v) {
  uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
  return putBytes(buf, cap, pos, b, 4);
}

bool putBe64(uint8_t* buf, size_t cap, size_t& pos, uint64_t v) {
  return putBe32(buf, cap, pos, uint32_t(v >> 32)) && putBe32(buf, cap, pos, uint32_t(v));
}

uint32_t be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

// Reads an OSC string at pos; false if not terminated inside the buffer.
bool readString(const uint8_t* buf, size_t len, size_t& pos, String& out) {
  size_t start = pos;
  while (pos < len && buf[pos] != 0) pos++;
  if (pos >= len) return false;
  out = String(reinterpret_cast<const char*>(buf + start));
  pos = pad4(pos + 1);
  return pos <= len;
}

}  // namespace

// ------------------------------------------------------------------ OscMessage

OscMessage& OscMessage::addInt(int64_t v) {
  OscArg a;
  a.type = (v >= INT32_MIN && v <= INT32_MAX) ? 'i' : 'h';
  a.i = v;
  args.push_back(a);
  return *this;
}

OscMessage& OscMessage::add(float v) {
  OscArg a;
  a.type = 'f';
  a.f = v;
  args.push_back(a);
  return *this;
}

OscMessage& OscMessage::add(double v) {
  OscArg a;
  a.type = 'd';
  a.f = v;
  args.push_back(a);
  return *this;
}

OscMessage& OscMessage::add(bool v) {
  OscArg a;
  a.type = v ? 'T' : 'F';
  args.push_back(a);
  return *this;
}

OscMessage& OscMessage::add(const char* v) {
  OscArg a;
  a.type = 's';
  a.s = v;
  args.push_back(a);
  return *this;
}

double OscMessage::getNumber(size_t n) const {
  if (n >= args.size()) return 0;
  const OscArg& a = args[n];
  switch (a.type) {
    case 'i':
    case 'h':
      return double(a.i);
    case 'f':
    case 'd':
      return a.f;
    case 'T':
      return 1;
    case 's':
      return a.s.toFloat();
    default:
      return 0;
  }
}

bool OscMessage::getBool(size_t n) const {
  if (n >= args.size()) return false;
  if (args[n].type == 'T') return true;
  if (args[n].type == 'F' || args[n].type == 'N') return false;
  return getNumber(n) != 0;
}

String OscMessage::getString(size_t n) const {
  if (n >= args.size()) return String();
  const OscArg& a = args[n];
  if (a.type == 's') return a.s;
  if (a.type == 'i' || a.type == 'h') return String(long(a.i));
  if (a.type == 'f' || a.type == 'd') return String(a.f, 6);
  return String();
}

size_t OscMessage::encode(uint8_t* buf, size_t cap) const {
  size_t pos = 0;
  if (!putString(buf, cap, pos, address.c_str())) return 0;
  String tags = ",";
  for (const OscArg& a : args) tags += a.type;
  if (!putString(buf, cap, pos, tags.c_str())) return 0;
  for (const OscArg& a : args) {
    bool ok = true;
    switch (a.type) {
      case 'i':
        ok = putBe32(buf, cap, pos, uint32_t(int32_t(a.i)));
        break;
      case 'h':
        ok = putBe64(buf, cap, pos, uint64_t(a.i));
        break;
      case 'f': {
        float f = float(a.f);
        uint32_t bits;
        memcpy(&bits, &f, 4);
        ok = putBe32(buf, cap, pos, bits);
        break;
      }
      case 'd': {
        uint64_t bits;
        memcpy(&bits, &a.f, 8);
        ok = putBe64(buf, cap, pos, bits);
        break;
      }
      case 's':
        ok = putString(buf, cap, pos, a.s.c_str());
        break;
      default:  // T F N carry no data
        break;
    }
    if (!ok) return 0;
  }
  return pos;
}

bool OscMessage::decode(const uint8_t* buf, size_t len) {
  args.clear();
  size_t pos = 0;
  if (len < 4 || buf[0] != '/') return false;  // bundles ('#bundle') are not supported
  if (!readString(buf, len, pos, address)) return false;
  String tags;
  if (pos >= len) return true;  // no type tags: no arguments
  if (!readString(buf, len, pos, tags) || tags.length() == 0 || tags[0] != ',') return false;
  for (size_t t = 1; t < tags.length(); t++) {
    OscArg a;
    a.type = tags[t];
    switch (a.type) {
      case 'i':
        if (pos + 4 > len) return false;
        a.i = int32_t(be32(buf + pos));
        pos += 4;
        break;
      case 'h':
        if (pos + 8 > len) return false;
        a.i = int64_t((uint64_t(be32(buf + pos)) << 32) | be32(buf + pos + 4));
        pos += 8;
        break;
      case 'f': {
        if (pos + 4 > len) return false;
        uint32_t bits = be32(buf + pos);
        float f;
        memcpy(&f, &bits, 4);
        a.f = f;
        pos += 4;
        break;
      }
      case 'd': {
        if (pos + 8 > len) return false;
        uint64_t bits = (uint64_t(be32(buf + pos)) << 32) | be32(buf + pos + 4);
        memcpy(&a.f, &bits, 8);
        pos += 8;
        break;
      }
      case 's':
        if (!readString(buf, len, pos, a.s)) return false;
        break;
      case 'T':
      case 'F':
      case 'N':
        break;
      default:
        return false;  // blobs, arrays, … not supported
    }
    args.push_back(a);
  }
  return true;
}

