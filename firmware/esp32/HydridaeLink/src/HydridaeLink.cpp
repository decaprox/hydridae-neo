#include "HydridaeLink.h"

namespace {
constexpr uint32_t kDiscoveryIntervalMs = 5000;
constexpr size_t kMaxPacket = 1472;  // fits one Ethernet frame
}  // namespace

// ------------------------------------------------------------------ HydridaeLink

HydridaeLink::HydridaeLink(const char* name) : name_(name) {}

bool HydridaeLink::begin(uint16_t localPort) {
  localPort_ = localPort;
  if (!udp_.begin(localPort_)) return false;
  if (!MDNS.begin(name_.c_str())) return false;
  MDNS.addService("osc", "udp", localPort_);
  MDNS.addServiceTxt("osc", "udp", "role", "device");
  discover();
  return true;
}

void HydridaeLink::setEngine(IPAddress ip, uint16_t port) {
  engineIP_ = ip;
  enginePort_ = port;
  engineFound_ = true;
  manualEngine_ = true;
}

void HydridaeLink::discover() {
  lastDiscovery_ = millis();
  int n = MDNS.queryService("hydridae", "udp");
  if (n <= 0) return;
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  engineIP_ = MDNS.address(0);
#else
  engineIP_ = MDNS.IP(0);
#endif
  enginePort_ = MDNS.port(0);
  engineFound_ = true;
}

void HydridaeLink::loop() {
  receive();
  if (!manualEngine_ && !engineFound_ && millis() - lastDiscovery_ > kDiscoveryIntervalMs) {
    discover();
  }
}

void HydridaeLink::receive() {
  static uint8_t buf[kMaxPacket];
  int size;
  while ((size = udp_.parsePacket()) > 0) {
    int n = udp_.read(buf, sizeof(buf));
    if (n <= 0) continue;
    OscMessage m;
    if (!m.decode(buf, size_t(n))) continue;
    // the engine may also address us with our prefix: /<name>/led → /led
    String prefix = "/" + name_;
    if (m.address.startsWith(prefix + "/")) m.address = m.address.substring(prefix.length());
    for (auto& h : handlers_) {
      if (h.first == m.address) h.second(m);
    }
  }
}

void HydridaeLink::on(const char* address, Handler handler) { handlers_.emplace_back(String(address), handler); }

bool HydridaeLink::send(OscMessage msg) {
  if (!engineFound_) return false;
  String prefix = "/" + name_;
  if (!msg.address.startsWith(prefix + "/")) {
    msg.address = prefix + (msg.address.startsWith("/") ? "" : "/") + msg.address;
  }
  static uint8_t buf[kMaxPacket];
  size_t n = msg.encode(buf, sizeof(buf));
  if (n == 0) return false;
  if (!udp_.beginPacket(engineIP_, enginePort_)) return false;
  udp_.write(buf, n);
  bool ok = udp_.endPacket();
  if (!ok && !manualEngine_) engineFound_ = false;  // engine moved? rediscover
  return ok;
}
