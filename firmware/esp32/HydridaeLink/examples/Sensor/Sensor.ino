// HydridaeLink example: sends an analog reading 10 times a second, switches the LED on /led.
//
// Engine side: examples/esp32.hyp (advertises _hydridae._udp, receives /sensor-1/adc,
// finds this board via mDNS and sends /led to it).

#include <HydridaeLink.h>
#include <WiFi.h>

const char* WIFI_SSID = "your-ssid";
const char* WIFI_PASSWORD = "your-password";
const int LED_PIN = 2;
const int SENSOR_PIN = 34;

HydridaeLink hy("sensor-1");  // not `link`: that name clashes with POSIX link()
unsigned long lastSend = 0;

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
  }
  Serial.printf("Wi-Fi: %s\n", WiFi.localIP().toString().c_str());

  hy.on("/led", [](const OscMessage& m) { digitalWrite(LED_PIN, m.getBool(0) ? HIGH : LOW); });
  hy.begin(9001);
  // Without multicast on the network: hy.setEngine(IPAddress(192, 168, 1, 10), 9000);
}

void loop() {
  hy.loop();
  if (millis() - lastSend >= 100) {
    lastSend = millis();
    hy.send("/adc", analogRead(SENSOR_PIN));        // → /sensor-1/adc <int>
    hy.send("/volts", analogReadMilliVolts(SENSOR_PIN) / 1000.0f);
  }
}
