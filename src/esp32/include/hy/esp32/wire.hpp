// The link between the engine and an ESP32 over its USB serial port: small binary frames, several
// channels in one. The board side is firmware/esp32/hyserial/hylink.h; both must agree.
//
// A frame on the line is COBS(type, body…, crc8) followed by 0x00. CRC-8: polynomial 0x07, init
// 0, over type and body. Bytes that do not make a valid frame (the ROM boot log at 115200 baud, a
// half frame after a reset) are dropped.
//
//   engine -> board
//     0x01 HELLO   (no body)            asks for INFO and every input's value now
//     0x02 SET     {ch u8, raw varint}… sets outputs
//     0x03 PING    (no body)            every 0.5 s while the board is ready; any frame from the
//                                       engine keeps the board's failsafe away
//   board -> engine
//     0x81 INFO    version u8, hash u32 LE, channels u8, boot u32 LE, reset u8
//                                       at boot and on HELLO; boot: a random number of this
//                                       boot, reset: why it booted (ResetReason). Version 1
//                                       had neither (6 bytes).
//     0x85 PONG    (no body)            the answer to PING
//     0x82 VALUES  {ch u8, raw varint}… inputs (digital on change, analog at their rate)
//     0x83 FLOATS  {ch u8, f32 LE}…     sensor readings
//     0x84 TEXT    UTF-8                a remark ("bh1750 at 0x23: no answer")
//
// varint: unsigned LEB128 (7 bits a byte, low first), at most 5 bytes.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace hy::esp32::wire {

using Bytes = std::vector<std::uint8_t>;

inline constexpr std::uint8_t version = 2;
inline constexpr std::size_t max_channels = 128;
inline constexpr std::size_t max_frame = 512; // decoded bytes; longer ones are dropped

enum class Type : std::uint8_t {
    Hello = 0x01,
    Set = 0x02,
    Ping = 0x03,
    Info = 0x81,
    Values = 0x82,
    Floats = 0x83,
    Text = 0x84,
    Pong = 0x85,
};

/// Why the board booted (esp_reset_reason() in fewer words).
enum class ResetReason : std::uint8_t {
    Unknown = 0,
    PowerOn = 1,
    External = 2, // the EN pin (the reset button, the USB auto-reset)
    Software = 3,
    Panic = 4, // a crash
    Watchdog = 5,
    DeepSleep = 6,
    Brownout = 7, // the supply dipped
};
std::string_view reset_name(std::uint8_t reason) noexcept;

struct Sample
{
    std::uint8_t ch = 0;
    std::uint32_t raw = 0;
    friend bool operator==(const Sample &, const Sample &) = default;
};
struct FSample
{
    std::uint8_t ch = 0;
    float value = 0;
    friend bool operator==(const FSample &, const FSample &) = default;
};
struct Info
{
    std::uint8_t version = 0;
    std::uint32_t hash = 0;
    std::uint8_t channels = 0;
    std::uint32_t boot = 0; // 0: version 1, unknown
    std::uint8_t reset = 0; // ResetReason
    friend bool operator==(const Info &, const Info &) = default;
};

struct Message
{
    Type type = Type::Hello;
    Info info;
    std::vector<Sample> values; // SET, VALUES
    std::vector<FSample> floats;
    std::string text;
    friend bool operator==(const Message &, const Message &) = default;
};

std::uint8_t crc8(std::span<const std::uint8_t> data) noexcept;
Bytes cobs_encode(std::span<const std::uint8_t> data);
std::optional<Bytes> cobs_decode(std::span<const std::uint8_t> frame);

/// A whole frame for the line (COBS and the trailing zero; HELLO also has a zero before it).
Bytes encode(const Message &m);
/// One frame as the deframer gives it (without the zero); nullopt for a damaged one.
std::optional<Message> decode(std::span<const std::uint8_t> frame);

/// Splits the byte stream at zeros. A run longer than a frame can be is dropped.
class Deframer
{
public:
    std::vector<Bytes> push(std::span<const std::uint8_t> data);

private:
    Bytes buf_;
    bool overflow_ = false;
};

} // namespace hy::esp32::wire
