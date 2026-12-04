#include "devices.hpp"

// A device module joins when its target is built and linked (src/hyd/CMakeLists.txt); its
// `nodes.hpp` declares `register_nodes(Registry &)`.
#if __has_include("hy/io_serial/nodes.hpp")
#include "hy/io_serial/nodes.hpp"
#define HYD_DEVICE_SERIAL 1
#endif
#if __has_include("hy/io_esp32/nodes.hpp")
#include "hy/io_esp32/nodes.hpp"
#define HYD_DEVICE_ESP32 1
#endif
#if __has_include("hy/io_osc/nodes.hpp")
#include "hy/io_osc/nodes.hpp"
#define HYD_DEVICE_OSC 1
#endif
#if __has_include("hy/io_midi/nodes.hpp")
#include "hy/io_midi/nodes.hpp"
#define HYD_DEVICE_MIDI 1
#endif
#if __has_include("hy/io_mqtt/nodes.hpp")
#include "hy/io_mqtt/nodes.hpp"
#define HYD_DEVICE_MQTT 1
#endif
#if __has_include("hy/io_net/nodes.hpp")
#include "hy/io_net/nodes.hpp"
#define HYD_DEVICE_NET 1
#endif
#if __has_include("hy/io_scpi/nodes.hpp")
#include "hy/io_scpi/nodes.hpp"
#define HYD_DEVICE_SCPI 1
#endif
#if __has_include("hy/io_modbus/nodes.hpp")
#include "hy/io_modbus/nodes.hpp"
#define HYD_DEVICE_MODBUS 1
#endif
#if __has_include("hy/io_ble/nodes.hpp")
#include "hy/io_ble/nodes.hpp"
#define HYD_DEVICE_BLE 1
#endif
#if __has_include("hy/io_sigrok/nodes.hpp")
#include "hy/io_sigrok/nodes.hpp"
#define HYD_DEVICE_SIGROK 1
#endif
#if __has_include("hy/cv/nodes.hpp")
#include "hy/cv/nodes.hpp"
#define HYD_DEVICE_CV 1
#endif
#if __has_include("hy/io_gpio/nodes.hpp")
#include "hy/io_gpio/nodes.hpp"
#define HYD_DEVICE_GPIO 1
#endif

namespace hy::hyd {

void register_devices([[maybe_unused]] Registry &registry)
{
#ifdef HYD_DEVICE_SERIAL
    io_serial::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_ESP32
    io_esp32::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_OSC
    io_osc::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_MIDI
    io_midi::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_MQTT
    io_mqtt::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_NET
    io_net::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_SCPI
    io_scpi::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_MODBUS
    io_modbus::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_GPIO
    io_gpio::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_BLE
    io_ble::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_SIGROK
    io_sigrok::register_nodes(registry);
#endif
#ifdef HYD_DEVICE_CV
    cv::register_nodes(registry);
#endif
}

std::vector<std::string> device_modules()
{
    std::vector<std::string> out;
#ifdef HYD_DEVICE_SERIAL
    out.emplace_back("serial");
#endif
#ifdef HYD_DEVICE_OSC
    out.emplace_back("osc");
#endif
#ifdef HYD_DEVICE_MIDI
    out.emplace_back("midi");
#endif
#ifdef HYD_DEVICE_MQTT
    out.emplace_back("mqtt");
#endif
#ifdef HYD_DEVICE_NET
    out.emplace_back("net");
#endif
#ifdef HYD_DEVICE_SCPI
    out.emplace_back("scpi");
#endif
#ifdef HYD_DEVICE_MODBUS
    out.emplace_back("modbus");
#endif
#ifdef HYD_DEVICE_GPIO
    out.emplace_back("gpio");
#endif
#ifdef HYD_DEVICE_BLE
    out.emplace_back("ble");
#endif
#ifdef HYD_DEVICE_SIGROK
    out.emplace_back("sigrok");
#endif
#ifdef HYD_DEVICE_CV
    out.emplace_back("cv");
#endif
    return out;
}

} // namespace hy::hyd
