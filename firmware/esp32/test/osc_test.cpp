// Host test of OscMessage: g++ -std=c++17 -I test -I HydridaeLink/src test/osc_test.cpp HydridaeLink/src/OscMessage.cpp
#include <cassert>
#include <cstdio>

#include "OscMessage.h"

static std::string hex(const uint8_t* b, size_t n) {
  std::string s;
  char t[4];
  for (size_t i = 0; i < n; i++) {
    snprintf(t, sizeof t, "%02x", b[i]);
    s += t;
  }
  return s;
}

int main() {
  // 1. Encoding matches the OSC spec byte for byte: /led ,i 1
  uint8_t buf[256];
  size_t n = OscMessage("/led").add(1).encode(buf, sizeof buf);
  assert(hex(buf, n) == "2f6c6564000000002c69000000000001");

  // 2. Decoding a packet from Hydridae (`osc.send` of `/led 1 0.5 on true`): ,ifsT
  const uint8_t pkt[] = {'/', 'l', 'e', 'd', 0, 0, 0, 0, ',', 'i', 'f', 's', 'T', 0, 0, 0,
                         0, 0, 0, 1, 0x3f, 0, 0, 0, 'o', 'n', 0, 0};
  OscMessage m;
  assert(m.decode(pkt, sizeof pkt));
  assert(m.address == "/led");
  assert(m.size() == 4);
  assert(m.getInt(0) == 1);
  assert(m.getFloat(1) == 0.5f);
  assert(m.getString(2) == "on");
  assert(m.getBool(3));

  // 3. Round trip with every supported type, including a 64-bit int and a double
  OscMessage r("/sensor-1/temp");
  r.add(21.5f).add(-3).add(5000000000L).add(2.25).add("x").add(false);
  n = r.encode(buf, sizeof buf);
  assert(n > 0 && n % 4 == 0);
  OscMessage back;
  assert(back.decode(buf, n));
  assert(back.address == "/sensor-1/temp" && back.size() == 6);
  assert(back.args[0].type == 'f' && back.getFloat(0) == 21.5f);
  assert(back.args[1].type == 'i' && back.getInt(1) == -3);
  assert(back.args[2].type == 'h' && back.args[2].i == 5000000000LL);
  assert(back.args[3].type == 'd' && back.getNumber(3) == 2.25);
  assert(back.getString(4) == "x" && !back.getBool(5));

  // 4. Malformed input is rejected, small buffers fail cleanly
  const uint8_t bad[] = {'/', 'x', 0, 0, ',', 'i', 0, 0, 1};  // int truncated
  assert(!OscMessage().decode(bad, sizeof bad));
  assert(OscMessage("/a/very/long/address").add(1).encode(buf, 8) == 0);

  puts("osc_test: ok");
  return 0;
}
