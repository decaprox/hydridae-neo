// HydridaeLink — ESP32 companion for the Hydridae engine (OSC over UDP + mDNS).
//
// The board:
//   * announces itself via mDNS as  <name>._osc._udp.local  (TXT role=device),
//   * finds the engine via mDNS     _hydridae._udp          (patch: `mdns.advertise _hydridae._udp …`),
//   * sends OSC messages  /<name>/<address> args…  to the engine,
//   * dispatches incoming OSC messages to handlers registered with on().
//
// Minimal OSC: int32 (i), int64 (h), float32 (f), float64 (d), string (s), true/false (T/F), nil (N).
// No dependencies besides the ESP32 Arduino core (WiFi, WiFiUdp, ESPmDNS).
#pragma once

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include <functional>
#include <vector>

#include "OscMessage.h"

class HydridaeLink {
 public:
  using Handler = std::function<void(const OscMessage&)>;

  explicit HydridaeLink(const char* name);

  // Call after Wi-Fi is connected. Starts UDP and mDNS.
  bool begin(uint16_t localPort = 9001);
  // Call often from loop(): receives messages and (re)discovers the engine.
  void loop();

  // Sends /<name><address> with one argument to the engine.
  bool send(const char* address, float value) { return send(OscMessage(address).add(value)); }
  bool send(const char* address, double value) { return send(OscMessage(address).add(value)); }
  bool send(const char* address, int value) { return send(OscMessage(address).add(value)); }
  bool send(const char* address, long value) { return send(OscMessage(address).add(value)); }
  bool send(const char* address, const char* value) { return send(OscMessage(address).add(value)); }
  // Sends a prepared message; its address is prefixed with /<name> unless it already starts so.
  bool send(OscMessage msg);

  // Handler for an incoming address (exact match, e.g. "/led").
  void on(const char* address, Handler handler);

  bool engineFound() const { return engineFound_; }
  IPAddress engineIP() const { return engineIP_; }
  uint16_t enginePort() const { return enginePort_; }
  // Skips discovery (networks without multicast).
  void setEngine(IPAddress ip, uint16_t port);

 private:
  void discover();
  void receive();

  String name_;
  uint16_t localPort_ = 9001;
  WiFiUDP udp_;
  bool engineFound_ = false;
  bool manualEngine_ = false;
  IPAddress engineIP_;
  uint16_t enginePort_ = 0;
  uint32_t lastDiscovery_ = 0;
  std::vector<std::pair<String, Handler>> handlers_;
};
