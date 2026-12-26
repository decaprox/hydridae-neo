// hylink: the board side of the link between Hydridae and a board over a USB serial port: an ESP32
// (Arduino-ESP32, UART0 through the board's USB chip), an STM32 (STM32duino, ARDUINO_ARCH_STM32:
// the chip's own USB as a CDC port, the Black Pill) or an RP2350 (Arduino-Pico,
// ARDUINO_ARCH_RP2040: the chip's own USB, the Pico 2). The engine side and the frame format:
// src/esp32/include/hy/esp32/wire.hpp (both must agree).
//
// The engine generates a firmware (main.cpp) that fills the tables below from the patch's
// `esp32`, `esp32s3`, `blackpill` or `pico2` node and calls hylink::run(). Without ARDUINO only the codec is compiled
// (host tests).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace hylink {

constexpr uint8_t VERSION = 2;
constexpr size_t MAX_FRAME = 512; // decoded

enum : uint8_t {
    T_HELLO = 0x01,
    T_SET = 0x02,
    T_PING = 0x03,
    T_INFO = 0x81,
    T_VALUES = 0x82,
    T_FLOATS = 0x83,
    T_TEXT = 0x84,
    T_PONG = 0x85,
};

inline uint8_t crc8(const uint8_t *p, size_t n)
{
    uint8_t crc = 0;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i)
            crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
    }
    return crc;
}

/// COBS without the trailing zero; `out` needs n + n / 254 + 1 bytes. Returns its length.
inline size_t cobs_encode(const uint8_t *in, size_t n, uint8_t *out)
{
    size_t code_at = 0, o = 1;
    uint8_t code = 1;
    for (size_t i = 0; i < n; ++i) {
        if (in[i] == 0) {
            out[code_at] = code;
            code_at = o++;
            code = 1;
            continue;
        }
        out[o++] = in[i];
        if (++code == 0xFF) {
            out[code_at] = code;
            code_at = o++;
            code = 1;
        }
    }
    out[code_at] = code;
    return o;
}

/// Decodes in place is not allowed; returns the decoded length, 0 for a damaged frame.
inline size_t cobs_decode(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    size_t i = 0, o = 0;
    while (i < n) {
        const uint8_t code = in[i++];
        if (code == 0)
            return 0;
        for (uint8_t k = 1; k < code; ++k) {
            if (i >= n || o >= cap)
                return 0;
            out[o++] = in[i++];
        }
        if (code != 0xFF && i < n) {
            if (o >= cap)
                return 0;
            out[o++] = 0;
        }
    }
    return o;
}

typedef void (*WriteFn)(const uint8_t *data, size_t n);

/// Builds one outgoing frame of one type; flushes itself when the next item would not fit.
class Frame
{
public:
    Frame(uint8_t type, WriteFn write)
        : type_(type)
        , write_(write)
    {
        reset();
    }
    void u8(uint8_t v) { buf_[n_++] = v; }
    void u32(uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            buf_[n_++] = (uint8_t)(v >> (8 * i));
    }
    void varint(uint32_t v)
    {
        while (v >= 0x80) {
            buf_[n_++] = (uint8_t)(v | 0x80);
            v >>= 7;
        }
        buf_[n_++] = (uint8_t)v;
    }
    void f32(float f)
    {
        uint32_t v;
        memcpy(&v, &f, 4);
        u32(v);
    }
    void bytes(const void *p, size_t n)
    {
        if (n > room())
            n = room();
        memcpy(buf_ + n_, p, n);
        n_ += n;
    }
    /// A channel with its value (VALUES, SET): at most 6 bytes.
    void sample(uint8_t ch, uint32_t raw)
    {
        if (room() < 6)
            flush();
        u8(ch);
        varint(raw);
    }
    void fsample(uint8_t ch, float v)
    {
        if (room() < 5)
            flush();
        u8(ch);
        f32(v);
    }
    size_t room() const { return sizeof(buf_) - 1 - n_; } // one for the CRC
    bool empty() const { return n_ <= 1; }
    /// Sends what there is (nothing when only the type is there, except for HELLO and INFO).
    void flush(bool even_empty = false)
    {
        if (empty() && !even_empty)
            return;
        buf_[n_] = crc8(buf_, n_);
        uint8_t out[sizeof(buf_) + sizeof(buf_) / 254 + 3];
        size_t len = cobs_encode(buf_, n_ + 1, out);
        out[len++] = 0;
        write_(out, len);
        reset();
    }

private:
    void reset()
    {
        n_ = 0;
        buf_[n_++] = type_;
    }
    uint8_t type_;
    WriteFn write_;
    uint8_t buf_[200]; // small frames: latency over throughput
    size_t n_ = 0;
};

/// Collects incoming bytes into frames; calls on_frame(type, body, n) for each valid one.
class Parser
{
public:
    template <class F>
    void feed(uint8_t b, F &&on_frame)
    {
        if (b != 0) {
            if (n_ < sizeof(in_))
                in_[n_++] = b;
            else
                overflow_ = true;
            return;
        }
        if (n_ && !overflow_) {
            const size_t len = cobs_decode(in_, n_, out_, sizeof(out_));
            if (len >= 2 && crc8(out_, len - 1) == out_[len - 1])
                on_frame(out_[0], out_ + 1, len - 2);
        }
        n_ = 0;
        overflow_ = false;
    }

private:
    uint8_t in_[MAX_FRAME + MAX_FRAME / 254 + 2];
    uint8_t out_[MAX_FRAME];
    size_t n_ = 0;
    bool overflow_ = false;
};

/// BMP180: temperature (°C) and pressure (Pa) from the raw readings and the calibration EEPROM
/// (AC1 AC2 AC3 AC4 AC5 AC6 B1 B2 MB MC MD, as read from 0xAA), as the datasheet computes them.
inline void bmp180_compute(const int16_t cal[11], int32_t ut, int32_t up, int oss, float &t_c,
                           float &p_pa)
{
    const int32_t ac1 = cal[0], ac2 = cal[1], ac3 = cal[2];
    const uint32_t ac4 = (uint16_t)cal[3];
    const int32_t ac5 = (uint16_t)cal[4], ac6 = (uint16_t)cal[5];
    const int32_t b1 = cal[6], b2 = cal[7], mc = cal[9], md = cal[10];
    int32_t x1 = ((ut - ac6) * ac5) >> 15;
    int32_t x2 = x1 + md == 0 ? 0 : (mc * 2048) / (x1 + md);
    const int32_t b5 = x1 + x2;
    t_c = (float)((b5 + 8) >> 4) / 10.0f;
    const int32_t b6 = b5 - 4000;
    x1 = (b2 * ((b6 * b6) >> 12)) >> 11;
    x2 = (ac2 * b6) >> 11;
    int32_t x3 = x1 + x2;
    const int32_t b3 = ((((ac1 * 4) + x3) << oss) + 2) / 4;
    x1 = (ac3 * b6) >> 13;
    x2 = (b1 * ((b6 * b6) >> 12)) >> 16;
    x3 = ((x1 + x2) + 2) >> 2;
    const uint32_t b4 = (ac4 * (uint32_t)(x3 + 32768)) >> 15;
    const uint32_t b7 = ((uint32_t)up - (uint32_t)b3) * (uint32_t)(50000 >> oss);
    if (b4 == 0) {
        p_pa = 0;
        return;
    }
    int32_t p = b7 < 0x80000000u ? (int32_t)((b7 * 2) / b4) : (int32_t)((b7 / b4) * 2);
    x1 = (p >> 8) * (p >> 8);
    x1 = (x1 * 3038) >> 16;
    x2 = (-7357 * p) >> 16;
    p += (x1 + x2 + 3791) >> 4;
    p_pa = (float)p;
}

// MH-Z19B (Winsen's datasheet): 9600 baud 8N1, frames of 9 bytes, 0xFF first, a checksum last. A
// command is FF 01 <command> <5 bytes> <checksum>; only a reading is answered: FF 86 <co2, high
// byte first> <temperature + 40: not in the datasheet> … <checksum>.
constexpr size_t MHZ19_FRAME = 9;
enum : uint8_t {
    MHZ19_READ = 0x86,
    MHZ19_ZERO = 0x87,  // the air now is 400 ppm
    MHZ19_ABC = 0x79,   // the automatic baseline correction: 0xA0 on, 0 off
    MHZ19_RANGE = 0x99, // the detection range, in the last two bytes
};

/// The two's complement of the sum of the bytes between the first and the checksum.
inline uint8_t mhz19_checksum(const uint8_t f[MHZ19_FRAME])
{
    uint8_t sum = 0;
    for (size_t i = 1; i + 1 < MHZ19_FRAME; ++i)
        sum = (uint8_t)(sum + f[i]);
    return (uint8_t)(0u - sum);
}

inline void mhz19_command(uint8_t f[MHZ19_FRAME], uint8_t command, uint8_t first = 0,
                          uint16_t last = 0)
{
    memset(f, 0, MHZ19_FRAME);
    f[0] = 0xFF;
    f[1] = 0x01;
    f[2] = command;
    f[3] = first;
    f[6] = (uint8_t)(last >> 8);
    f[7] = (uint8_t)last;
    f[8] = mhz19_checksum(f);
}

/// The answer to MHZ19_READ, a byte at a time; true when a whole good one is in.
struct Mhz19Reply
{
    uint8_t buf[MHZ19_FRAME];
    uint8_t n;

    bool feed(uint8_t b)
    {
        buf[n++] = b;
        if (n < MHZ19_FRAME)
            return resync();
        if (buf[0] == 0xFF && buf[1] == MHZ19_READ && buf[8] == mhz19_checksum(buf)) {
            n = 0;
            return true;
        }
        --n; // not a frame: from the next byte that can begin one
        memmove(buf, buf + 1, n);
        return resync();
    }
    int co2() const { return buf[2] * 256 + buf[3]; }
    int temperature() const { return (int)buf[4] - 40; }

private:
    /// Drops what cannot be the beginning of a frame. Always false: no frame yet.
    bool resync()
    {
        while (n > 0 && !(buf[0] == 0xFF && (n < 2 || buf[1] == MHZ19_READ))) {
            --n;
            memmove(buf, buf + 1, n);
        }
        return false;
    }
};

/// BMP180: a pressure conversion's time at each oversampling (the datasheet's maxima: 4.5, 7.5,
/// 13.5, 25.5 ms, rounded up); a temperature one takes 4.5 ms.
constexpr uint32_t BMP180_PRESSURE_US[4] = {5000, 8000, 14000, 26000};
constexpr uint32_t BMP180_TEMPERATURE_US = 5000;
/// Ultra high resolution: the least noise. A reading (a temperature, then a pressure) takes
/// 31 ms, so it gives about 32 a second at most.
constexpr uint8_t BMP180_OSS = 3;

/// A stepper's motion, advanced one tick at a time: a trapezoid towards the target, braking in
/// time to stop on it.
struct Motion
{
    float v = 0;   // steps/s, signed
    float acc = 0; // the fraction of a step done
};

/// One tick of `dt` seconds with `to_go` = target - position. Returns the step to make: -1, 0 or
/// +1. accel 0: no ramps.
inline int motion_tick(Motion &m, int32_t to_go, float vmax, float accel, float dt)
{
    if (to_go == 0 && (accel <= 0 || m.v * m.v <= 2 * accel)) { // there (or less than a step off)
        m.v = 0;
        m.acc = 0;
        return 0;
    }
    const float want = to_go > 0 ? 1.0f : to_go < 0 ? -1.0f : 0.0f;
    if (accel <= 0) {
        m.v = want * vmax;
    } else {
        const float dv = accel * dt;
        const float stop = m.v * m.v / (2 * accel); // steps to stop in
        const bool away = m.v * want < 0 || want == 0;
        const float dist = (float)(to_go < 0 ? -(int64_t)to_go : to_go);
        if (m.v != 0 && (away || dist <= stop + 0.5f || (m.v > 0 ? m.v : -m.v) > vmax)) {
            // brake (towards 0, not past it)
            if (m.v > 0)
                m.v = m.v > dv ? m.v - dv : 0;
            else
                m.v = -m.v > dv ? m.v + dv : 0;
            // a slow crawl at the end: at least the speed one tick of acceleration gives
            if (!away && m.v == 0 && want != 0)
                m.v = want * dv;
        } else {
            m.v += want * dv;
            if (m.v > vmax)
                m.v = vmax;
            if (m.v < -vmax)
                m.v = -vmax;
        }
    }
    m.acc += (m.v > 0 ? m.v : -m.v) * dt;
    if (m.acc < 1)
        return 0;
    m.acc -= 1;
    if (to_go == 0) // braking late (the target jumped onto it): never past it
        return 0;
    return m.v > 0 ? 1 : -1;
}

/// Reads the {ch, varint} pairs of a SET body.
template <class F>
inline bool each_sample(const uint8_t *p, size_t n, F &&f)
{
    size_t i = 0;
    while (i < n) {
        const uint8_t ch = p[i++];
        uint32_t v = 0;
        int shift = 0;
        for (;;) {
            if (i >= n || shift > 28)
                return false;
            const uint8_t b = p[i++];
            v |= (uint32_t)(b & 0x7F) << shift;
            shift += 7;
            if (!(b & 0x80))
                break;
        }
        f(ch, v);
    }
    return true;
}

// RP2: a PIO state machine clocks every bridge ADC reading out as soon as DOUT goes low, with the
// SCK timing held by the hardware (nothing can keep SCK high past 60 µs), and pushes it into its
// RX FIFO (joined: 8 deep): the loop only takes the readings. At 2 MHz: SCK high 1 µs, low 1 µs a
// bit. Here, not under ARDUINO: the host tests run it on a model of the PIO.
//
//     .side_set 1                    ; SCK; in pins: DOUT
//     .wrap_target
// 0:  set x, 23          side 0      ; 24 bits
// 1:  wait 0 pin 0       side 0      ; DOUT low: a reading is there
// 2:  nop                side 1 [1]  ; bits: SCK high (DOUT changes after the rising edge)
// 3:  in pins, 1         side 0      ;   sampled as SCK falls, MSB first
// 4:  jmp x-- 2          side 0
// 5:  mov y, osr         side 0      ; the extra pulses − 1 (0, 1, 2: 25, 26, 27 in all)
// 6:  nop                side 1 [1]
// 7:  jmp y-- 6          side 0 [1]
// 8:  push noblock       side 0      ; a full FIFO drops it (the loop is 8 readings behind)
//     .wrap
static const uint16_t bridge_pio_code[] = {0xE037, 0x2020, 0xB142, 0x4001, 0x0042,
                                           0xA047, 0xB142, 0x0186, 0x8000};
constexpr uint32_t BRIDGE_PIO_HZ = 2000000;

// RP2: an I2C bus on a PIO state machine, on any two pins with SCL the one after SDA: the program
// of pico-examples' pio/i2c (Copyright (c) 2021 Raspberry Pi (Trading) Ltd., BSD-3-Clause), as
// pioasm assembles it. Side-set (optional) drives SCL's pindir, OUT/SET SDA's; the pads' output
// enables are inverted, so pindir 1 releases a line (the pull-ups take it high) and 0 pulls it low.
// 32 cycles a bit. Autopull at 16 bits (a word in the top half of a FIFO entry); autopush at 8.
//
// A TX word: | 15:10 n: the next n + 1 words are instructions to execute (a start, a stop) |
// 9 final: a NAK is no error | 8:1 the byte | 0 the ACK slot: 1 releases SDA (a write's, the last
// byte read), 0 acknowledges (a byte read). A NAK that is not final halts the state machine on
// `irq wait 0 rel`: its IRQ flag is the error.
//
//     .side_set 1 opt pindirs
// do_nack:
// 0:  jmp y-- entry_point           ; a NAK that was expected: go on
// 1:  irq wait 0 rel                ; otherwise stop, ask for help
// do_byte:
// 2:  set x, 7                      ; 8 bits
// bitloop:
// 3:  out pindirs, 1         [7]    ; the bit to write (all ones to read)
// 4:  nop             side 1 [2]    ; SCL rising edge
// 5:  wait 1 pin, 1          [4]    ; clock stretching
// 6:  in pins, 1             [7]    ; sample SDA in the middle of SCL high
// 7:  jmp x-- bitloop side 0 [7]    ; SCL falling edge
// 8:  out pindirs, 1         [7]    ; the ACK slot
// 9:  nop             side 1 [7]
// 10: wait 1 pin, 1          [7]
// 11: jmp pin do_nack side 0 [2]    ; SDA high: NAK
// entry_point: .wrap_target
// 12: out x, 6                      ; the instruction count
// 13: out y, 1                      ; final
// 14: jmp !x do_byte
// 15: out null, 32                  ; instructions: the rest of this word is none
// do_exec:
// 16: out exec, 16
// 17: jmp x-- do_exec
//     .wrap
static const uint16_t i2c_pio_code[] = {0x008C, 0xC030, 0xE027, 0x6781, 0xBA42, 0x24A1,
                                        0x4701, 0x1743, 0x6781, 0xBF42, 0x27A1, 0x12C0,
                                        0x6026, 0x6041, 0x0022, 0x6060, 0x60F0, 0x0050};
constexpr uint8_t I2C_PIO_ENTRY = 12;
// what a start, a stop and a repeated start execute: set pindirs (SDA) side (SCL) [7]
enum : uint16_t {
    I2C_SC0_SD0 = 0xF780, // SCL low, SDA low
    I2C_SC0_SD1 = 0xF781,
    I2C_SC1_SD0 = 0xFF80,
    I2C_SC1_SD1 = 0xFF81, // both released: idle
};
constexpr size_t I2C_MAX_BYTES = 32;
constexpr size_t I2C_MAX_WORDS = I2C_MAX_BYTES + 10;

/// The TX words of one transfer: a start (a repeated start after a transfer without a stop), the
/// address, then each byte written, or a 0xFF each to read (the last one not acknowledged), and a
/// stop if asked. The last byte written is final (its NAK is no error), as in pico-examples.
inline size_t i2c_pio_words(uint16_t *w, bool repeated, uint8_t addr, bool read, const uint8_t *p,
                            size_t n, bool stop)
{
    size_t k = 0;
    if (repeated) {
        w[k++] = 3u << 10;
        w[k++] = I2C_SC0_SD1;
        w[k++] = I2C_SC1_SD1;
        w[k++] = I2C_SC1_SD0;
        w[k++] = I2C_SC0_SD0;
    } else {
        w[k++] = 1u << 10; // the bus is idle: SDA low, then SCL
        w[k++] = I2C_SC1_SD0;
        w[k++] = I2C_SC0_SD0;
    }
    w[k++] = (uint16_t)((addr << 2) | (read ? 3u : 1u));
    for (size_t i = 0; i < n; ++i) {
        const bool last = i + 1 == n;
        if (read)
            w[k++] = (uint16_t)((0xFFu << 1) | (last ? (1u << 9) | 1u : 0u));
        else
            w[k++] = (uint16_t)((p[i] << 1) | (last ? 1u << 9 : 0u) | 1u);
    }
    if (stop) {
        w[k++] = 2u << 10;
        w[k++] = I2C_SC0_SD0; // SDA unknown: low first
        w[k++] = I2C_SC1_SD0;
        w[k++] = I2C_SC1_SD1;
    }
    return k;
}

} // namespace hylink

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#if defined(ARDUINO_ARCH_STM32)
#define HYLINK_STM32 1
#include <stm32yyxx_ll_adc.h> // VDDA from the internal reference
#elif defined(ARDUINO_ARCH_RP2040) // Arduino-Pico: the RP2040 and the RP2350
#define HYLINK_RP2 1
#include <hardware/clocks.h>
#include <hardware/gpio.h>
#include <hardware/pio.h>
#include <hardware/pwm.h>
#include <pico/rand.h>
#include <pico/time.h>
#else
#define HYLINK_ESP32 1
#include <esp_timer.h>
#endif

namespace hylink {

// ------------------------------------------------------------------------------ the tables

struct DigitalIn
{
    uint8_t ch, gpio;
    bool invert;
    uint16_t debounce_ms;
    // state
    uint8_t stable, last;
    uint32_t changed_ms;
};
struct AnalogIn
{
    uint8_t ch, gpio;
    uint32_t period_us;
    bool millivolts;
    uint32_t next_us;
};
struct TouchIn
{
    uint8_t ch, gpio;
    uint32_t period_us;
    uint32_t next_us;
};

enum SensorKind : uint8_t { BH1750, SHT31, MPU6050, BMP180 };
struct Sensor
{
    uint8_t ch; // the first of its channels
    uint8_t bus;
    SensorKind kind;
    uint8_t addr;
    uint32_t period_us;
    uint32_t next_us;
    bool ok;
    uint32_t complained_ms;
    // a reading in several steps (BMP180: start a conversion, come back when it is done)
    uint8_t phase;
    uint32_t started_us;
    int32_t raw;
    int16_t cal[11];
    uint8_t oss; // BMP180: its oversampling
    // not answering: tried again once a second, not at its rate (each try is I2C time)
    uint32_t tried_ms;
    // readings failed in a row: a few are a glitch on the bus (a servo's current, a long
    // wire), tried again at the rate; more, and the sensor is taken as gone
    uint8_t fails;
    uint16_t failed; // since the last complaint
};

/// Readings in a row that may fail before the sensor is tried only once a second.
constexpr uint8_t SENSOR_FAILS_MAX = 8;

constexpr uint8_t NO_PIN = 0xFF;
constexpr uint32_t STEP_TICK_US = 50;

/// A STEP/DIR stepper driver. The timer task makes the steps; the loop sets the target and
/// reports the position.
struct Stepper
{
    uint8_t step, dir, en, home; // NO_PIN: none
    bool dir_invert, en_high, home_low;
    uint8_t ch_position;
    uint32_t period_us; // position reports
    volatile float vmax;
    float accel;
    volatile int32_t target, pos;
    volatile bool enabled, zero;
    // the timer task's
    Motion m;
    int8_t dirstate;
    // the loop's
    uint32_t next_us;
    int32_t sent;
    bool sent_any;
    // failsafe: brake to a stop, then switch the driver off
    volatile bool off_when_stopped;
};

/// A 24-bit bridge ADC of the HX711 kind (HX711, HX710A/B, TM7711) on DOUT and SCK.
struct Bridge
{
    uint8_t ch_value;
    uint8_t dout, sck;
    uint8_t pulses;     // 25, 26, 27: what the next reading is of
    uint32_t period_us; // a value this often at most: the mean of the readings since the last
    // state: every reading is taken as soon as DOUT says it is there
    uint32_t next_us; // when the next value is due
    int32_t tare;
    bool tare_next; // the next reading becomes 0
    bool primed;    // a reading was made: the chip is on `pulses`'s input
    uint32_t waiting_ms, complained_ms;
    int64_t sum; // the readings since the last value
    uint16_t n;
    int8_t sm; // RP2: the PIO state machine clocking it out (4 × PIO + SM); -1: by the CPU
};

#ifdef HYLINK_STM32
/// A UART on given pins: STM32duino 3 made HardwareSerial an interface.
#if defined(STM32_CORE_VERSION_MAJOR) && STM32_CORE_VERSION_MAJOR >= 3
using PinUart = ::Uart;
#else
using PinUart = ::HardwareSerial;
#endif
#endif

/// An MH-Z19B CO2 sensor on a UART.
struct Mhz19
{
    Stream *port;
    uint8_t ch_co2, ch_temperature, ch_ready;
    uint8_t uart; // its number, for messages
    uint16_t range;
    bool abc;
    uint32_t period_ms;
    // state
    uint32_t next_ms; // when the next command may go
    uint32_t asked_ms;
    bool waiting;   // for the answer to a reading
    uint8_t to_set; // settings still to send: 2 the range, 1 the ABC
    bool ok;        // it answers: its settings were sent since it began to
    bool warm;      // it has answered for MHZ19_WARM_MS
    uint32_t ok_ms; // since when it answers
    bool calibrate; // asked for by the engine
    uint8_t fails;  // readings without an answer, in a row
    uint32_t complained_ms;
    Mhz19Reply reply;
};

struct Firmware
{
    uint32_t baud, hash;
    uint8_t channels;
    DigitalIn *din;
    size_t din_n;
    AnalogIn *ain;
    size_t ain_n;
    TouchIn *tin;
    size_t tin_n;
    Sensor *sensors;
    size_t sensors_n;
    Stepper *steppers;
    size_t steppers_n;
    void (*setup)();                     // pin modes, buses, initial outputs
    void (*set)(uint8_t ch, uint32_t v); // a SET sample
    uint32_t failsafe_ms;                // 0: none
    void (*failsafe)();                  // outputs to their safe values, steppers stopped
    Bridge *bridges;
    size_t bridges_n;
    Mhz19 *co2s;
    size_t co2s_n;
};

// ------------------------------------------------------------------------------ outputs

#ifdef HYLINK_STM32
// PWM on the timer channel STM32duino's pin map gives the pin; the channels of a timer share its
// frequency (the engine refuses a config where they would differ).
struct PwmOut
{
    uint32_t pin;
    HardwareTimer *timer;
    uint32_t channel;
    uint8_t bits;
};
static PwmOut pwm_outs[24];
static size_t pwm_n = 0;

inline HardwareTimer *timer_of(TIM_TypeDef *instance)
{
    static TIM_TypeDef *instances[12];
    static HardwareTimer *timers[12];
    for (size_t i = 0; i < 12; ++i) {
        if (instances[i] == instance)
            return timers[i];
        if (!instances[i]) {
            instances[i] = instance;
            timers[i] = new HardwareTimer(instance);
            return timers[i];
        }
    }
    return nullptr;
}

inline void pwm_attach(uint32_t pin, uint8_t ledc, uint32_t freq, uint8_t bits)
{
    (void)ledc;
    const PinName pn = digitalPinToPinName(pin);
    TIM_TypeDef *instance = (TIM_TypeDef *)pinmap_peripheral(pn, PinMap_TIM);
    HardwareTimer *t = instance ? timer_of(instance) : nullptr;
    if (!t || pwm_n >= sizeof pwm_outs / sizeof pwm_outs[0])
        return;
    const uint32_t channel = STM_PIN_CHANNEL(pinmap_function(pn, PinMap_TIM));
    t->setMode(channel, TIMER_OUTPUT_COMPARE_PWM1, pin);
    t->setOverflow(freq, HERTZ_FORMAT);
    t->setCaptureCompare(channel, 0, (TimerCompareFormat_t)bits);
    t->resume();
    pwm_outs[pwm_n++] = PwmOut{pin, t, channel, bits};
}

inline void pwm_write(uint32_t pin, uint8_t ledc, uint32_t duty)
{
    (void)ledc;
    for (size_t i = 0; i < pwm_n; ++i)
        if (pwm_outs[i].pin == pin)
            pwm_outs[i].timer->setCaptureCompare(pwm_outs[i].channel, duty,
                                                 (TimerCompareFormat_t)pwm_outs[i].bits);
}
#elif defined(HYLINK_RP2)
// PWM on the pin's slice (GPIO n: slice n / 2 mod 8, channel A or B): the SDK's, not analogWrite's
// (one frequency and range for every pin). The two channels of a slice share its frequency (the
// engine refuses a config where they would differ).
static uint16_t pwm_top[48];

inline void pwm_attach(uint32_t pin, uint8_t ledc, uint32_t freq, uint8_t bits)
{
    (void)ledc;
    if (pin >= sizeof pwm_top / sizeof pwm_top[0])
        return;
    const uint32_t top = (1u << bits) - 1u;
    const uint slice = pwm_gpio_to_slice_num(pin);
    float div = (float)clock_get_hz(clk_sys) / ((float)freq * (float)(top + 1u));
    if (div < 1.0f)
        div = 1.0f;
    if (div > 255.9375f)
        div = 255.9375f;
    pwm_top[pin] = (uint16_t)top;
    pwm_set_clkdiv(slice, div);
    pwm_set_wrap(slice, (uint16_t)top);
    pwm_set_gpio_level(pin, 0);
    gpio_set_function(pin, GPIO_FUNC_PWM);
    pwm_set_enabled(slice, true);
}

inline void pwm_write(uint32_t pin, uint8_t ledc, uint32_t duty)
{
    (void)ledc;
    if (pin >= sizeof pwm_top / sizeof pwm_top[0])
        return;
    const uint32_t top = pwm_top[pin];
    // the full count is high all the period (top + 1: not at 16 bits, the level is 16-bit)
    pwm_set_gpio_level(pin, (uint16_t)(duty >= top && top < 0xFFFFu ? top + 1u : duty));
}
#else
inline void pwm_attach(uint8_t gpio, uint8_t ledc, uint32_t freq, uint8_t bits)
{
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    (void)ledc;
    ledcAttach(gpio, freq, bits);
#else
    ledcSetup(ledc, freq, bits);
    ledcAttachPin(gpio, ledc);
#endif
}

inline void pwm_write(uint8_t gpio, uint8_t ledc, uint32_t duty)
{
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
    (void)ledc;
    ledcWrite(gpio, duty);
#else
    (void)gpio;
    ledcWrite(ledc, duty);
#endif
}
#endif // HYLINK_STM32, HYLINK_RP2

/// A servo pulse in microseconds on a 50 Hz, 16-bit channel.
inline void servo_write(uint32_t gpio, uint8_t ledc, uint32_t us)
{
    pwm_write(gpio, ledc, (uint32_t)((uint64_t)us * 65535u / 20000u));
}

// ------------------------------------------------------------------------------ PIO (RP2)

#ifdef HYLINK_RP2
enum PioProgram : uint8_t { PIO_BRIDGE, PIO_I2C, PIO_PROGRAMS };

/// A free state machine on a PIO that has the program or room for it (each program is loaded once
/// a PIO): false if none.
inline bool pio_claim(PioProgram which, const uint16_t *code, uint8_t len, PIO &pio, uint &sm,
                      uint &offset)
{
    static int offsets[PIO_PROGRAMS][NUM_PIOS];
    static bool init = false;
    if (!init) {
        for (auto &row : offsets)
            for (int &o : row)
                o = -1;
        init = true;
    }
    pio_program_t prog = {};
    prog.instructions = code;
    prog.length = len;
    prog.origin = -1;
    for (uint i = 0; i < NUM_PIOS; ++i) {
        PIO p = pio_get_instance(i);
        const int s = pio_claim_unused_sm(p, false);
        if (s < 0)
            continue;
        int &off = offsets[which][i];
        if (off < 0) {
            if (!pio_can_add_program(p, &prog)) {
                pio_sm_unclaim(p, (uint)s);
                continue;
            }
            off = (int)pio_add_program(p, &prog);
        }
        pio = p;
        sm = (uint)s;
        offset = (uint)off;
        return true;
    }
    return false;
}

/// An I2C bus on a PIO state machine (i2c_pio_code): Wire's interface, as the sensors use it. A
/// transfer is at most I2C_MAX_BYTES; it blocks until done, 25 ms at most.
class PioWire : public HardwareI2C
{
public:
    PioWire(uint8_t sda, uint8_t scl)
        : sda_(sda)
        , scl_(scl)
    {
    }

    void begin() override
    {
        const uint8_t len = sizeof i2c_pio_code / sizeof i2c_pio_code[0];
        if (ok_ || !pio_claim(PIO_I2C, i2c_pio_code, len, pio_, sm_, off_))
            return;
        pio_sm_config c = pio_get_default_sm_config();
        sm_config_set_wrap(&c, off_ + I2C_PIO_ENTRY, off_ + len - 1u);
        sm_config_set_sideset(&c, 2, true, true); // one pin, optional, on pindirs
        sm_config_set_out_pins(&c, sda_, 1);
        sm_config_set_set_pins(&c, sda_, 1);
        sm_config_set_in_pins(&c, sda_); // in pin 1: SCL, for `wait 1 pin, 1`
        sm_config_set_sideset_pins(&c, scl_);
        sm_config_set_jmp_pin(&c, sda_);
        sm_config_set_out_shift(&c, false, true, 16);
        sm_config_set_in_shift(&c, false, true, 8);
        sm_config_set_clkdiv(&c, div());
        // no glitch on the bus while the pins are taken: released (OE inverted), pulled up
        const uint32_t both = (1u << sda_) | (1u << scl_);
        gpio_pull_up(sda_);
        gpio_pull_up(scl_);
        pio_sm_set_pins_with_mask(pio_, sm_, both, both);
        pio_sm_set_pindirs_with_mask(pio_, sm_, both, both);
        pio_gpio_init(pio_, sda_);
        gpio_set_oeover(sda_, GPIO_OVERRIDE_INVERT);
        pio_gpio_init(pio_, scl_);
        gpio_set_oeover(scl_, GPIO_OVERRIDE_INVERT);
        pio_sm_set_pins_with_mask(pio_, sm_, 0, both);
        // its IRQ flag is a status, no interrupt
        const auto src = (pio_interrupt_source)((uint)pis_interrupt0 + sm_);
        pio_set_irq0_source_enabled(pio_, src, false);
        pio_set_irq1_source_enabled(pio_, src, false);
        pio_interrupt_clear(pio_, sm_);
        pio_sm_init(pio_, sm_, off_ + I2C_PIO_ENTRY, &c);
        pio_sm_set_enabled(pio_, sm_, true);
        ok_ = true;
    }
    void begin(uint8_t) override { begin(); } // no target mode
    void end() override {}
    void setClock(uint32_t hz) override
    {
        hz_ = hz ? hz : 100000;
        if (ok_)
            pio_sm_set_clkdiv(pio_, sm_, div());
    }

    void beginTransmission(uint8_t addr) override
    {
        addr_ = addr;
        tx_n_ = 0;
    }
    size_t write(uint8_t b) override
    {
        if (tx_n_ >= I2C_MAX_BYTES)
            return 0;
        tx_[tx_n_++] = b;
        return 1;
    }
    size_t write(const uint8_t *p, size_t n) override
    {
        size_t k = 0;
        while (k < n && write(p[k]))
            ++k;
        return k;
    }
    using Print::write;
    /// 0: done; 2: not acknowledged (or no bus); 5: timed out.
    uint8_t endTransmission(bool stop) override
    {
        uint16_t w[I2C_MAX_WORDS];
        const size_t n = i2c_pio_words(w, held_, addr_, false, tx_, tx_n_, stop);
        const uint8_t r = transfer(w, n, nullptr, 0);
        held_ = r == 0 && !stop;
        return r;
    }
    uint8_t endTransmission() override { return endTransmission(true); }
    size_t requestFrom(uint8_t addr, size_t n, bool stop) override
    {
        rx_n_ = rx_at_ = 0;
        if (n > I2C_MAX_BYTES)
            n = I2C_MAX_BYTES;
        uint16_t w[I2C_MAX_WORDS];
        const size_t k = i2c_pio_words(w, held_, addr, true, nullptr, n, stop);
        const uint8_t r = transfer(w, k, rx_, n);
        held_ = r == 0 && !stop;
        if (r != 0)
            return 0;
        rx_n_ = n;
        return n;
    }
    size_t requestFrom(uint8_t addr, size_t n) override { return requestFrom(addr, n, true); }
    int available() override { return (int)(rx_n_ - rx_at_); }
    int read() override { return rx_at_ < rx_n_ ? rx_[rx_at_++] : -1; }
    int peek() override { return rx_at_ < rx_n_ ? rx_[rx_at_] : -1; }
    void onReceive(void (*)(int)) override {}
    void onRequest(void (*)(void)) override {}

private:
    static constexpr uint32_t TIMEOUT_US = 25000;

    float div() const { return (float)clock_get_hz(clk_sys) / (32.0f * (float)hz_); }
    bool nak() const { return pio_interrupt_get(pio_, sm_); }

    /// Runs the words; the bytes read (after the address byte, which comes back too) into rx.
    /// Every byte on the bus is pushed (autopush at 8): those of a write are dropped.
    uint8_t transfer(const uint16_t *w, size_t n, uint8_t *rx, size_t rx_n)
    {
        if (!ok_)
            return 2;
        const uint32_t t0 = micros();
        while (!pio_sm_is_rx_fifo_empty(pio_, sm_))
            (void)pio_sm_get(pio_, sm_);
        size_t i = 0, got = 0;
        bool skip = rx != nullptr; // the address byte
        uint8_t r = 0;
        while (i < n || got < rx_n) {
            if (nak()) {
                r = 2;
                break;
            }
            if (micros() - t0 > TIMEOUT_US) {
                r = 5;
                break;
            }
            if (i < n && !pio_sm_is_tx_fifo_full(pio_, sm_))
                put(w[i++]);
            while (!pio_sm_is_rx_fifo_empty(pio_, sm_)) {
                const uint8_t b = (uint8_t)pio_sm_get(pio_, sm_);
                if (skip)
                    skip = false;
                else if (rx && got < rx_n)
                    rx[got++] = b;
            }
        }
        if (r == 0) // done when the state machine waits for words again
            r = idle(t0);
        if (r != 0)
            recover();
        return r;
    }

    uint8_t idle(uint32_t t0)
    {
        const uint32_t stall = 1u << (PIO_FDEBUG_TXSTALL_LSB + sm_);
        pio_->fdebug = stall;
        while (!(pio_->fdebug & stall)) {
            if (nak())
                return 2;
            if (micros() - t0 > TIMEOUT_US)
                return 5;
            while (!pio_sm_is_rx_fifo_empty(pio_, sm_))
                (void)pio_sm_get(pio_, sm_);
        }
        return nak() ? 2 : 0;
    }

    void put(uint16_t v)
    {
        // in the top half: autopull at 16 takes those bits, MSB first (pico-examples writes a
        // halfword, which the bus repeats in both halves: the same)
        pio_sm_put(pio_, sm_, (uint32_t)v << 16);
    }

    /// After a NAK or a timeout: the state machine back at its entry with nothing half done (a
    /// restart clears the shift counters and a stalled IRQ wait), then a stop on the bus.
    void recover()
    {
        held_ = false;
        pio_sm_set_enabled(pio_, sm_, false);
        pio_sm_clear_fifos(pio_, sm_);
        pio_sm_restart(pio_, sm_);
        pio_interrupt_clear(pio_, sm_);
        pio_sm_exec(pio_, sm_, pio_encode_jmp(off_ + I2C_PIO_ENTRY));
        pio_sm_set_enabled(pio_, sm_, true);
        const uint16_t stop[] = {2u << 10, I2C_SC0_SD0, I2C_SC1_SD0, I2C_SC1_SD1};
        for (const uint16_t v : stop)
            put(v); // the TX FIFO is empty: four fit
        const uint32_t t0 = micros();
        while (!pio_sm_is_tx_fifo_empty(pio_, sm_) && micros() - t0 < 1000)
            ;
    }

    uint8_t sda_, scl_;
    uint32_t hz_ = 100000;
    PIO pio_ = nullptr;
    uint sm_ = 0, off_ = 0;
    bool ok_ = false, held_ = false; // held: the last transfer had no stop
    uint8_t addr_ = 0;
    uint8_t tx_[I2C_MAX_BYTES], rx_[I2C_MAX_BYTES];
    size_t tx_n_ = 0, rx_n_ = 0, rx_at_ = 0;
};
#endif // HYLINK_RP2

// ------------------------------------------------------------------------------ sensors

#ifdef HYLINK_STM32
typedef TwoWire I2cBus;
/// The buses, set by the generated hy_setup (a TwoWire of the pins: the controller they are on).
static TwoWire *wires[3] = {&Wire, &Wire, &Wire};
inline TwoWire &bus_of(uint8_t bus)
{
    return *wires[bus < 3 ? bus : 0];
}
#elif defined(HYLINK_RP2)
typedef HardwareI2C I2cBus;
/// The buses: Wire (I2C0) and Wire1 (I2C1), then the PIO ones set by the generated hy_setup.
static HardwareI2C *wires[2 + 12] = {&Wire, &Wire1};
inline HardwareI2C &bus_of(uint8_t bus)
{
    return bus < sizeof wires / sizeof wires[0] && wires[bus] ? *wires[bus] : Wire;
}
#else
typedef TwoWire I2cBus;
inline TwoWire &bus_of(uint8_t bus)
{
    return bus ? Wire1 : Wire;
}
#endif

inline bool i2c_write(I2cBus &w, uint8_t addr, const uint8_t *p, size_t n)
{
    w.beginTransmission(addr);
    w.write(p, n);
    return w.endTransmission() == 0;
}

inline bool i2c_read(I2cBus &w, uint8_t addr, uint8_t *p, size_t n)
{
#ifdef HYLINK_STM32
    if (w.requestFrom((uint8_t)addr, (uint8_t)n) != n)
#elif defined(HYLINK_RP2)
    if (w.requestFrom((uint8_t)addr, (size_t)n) != n)
#else
    if (w.requestFrom((uint16_t)addr, (uint8_t)n) != n)
#endif
        return false;
    for (size_t i = 0; i < n; ++i)
        p[i] = (uint8_t)w.read();
    return true;
}

/// Reads `n` bytes from register `reg`, with a repeated start between the two.
inline bool i2c_read_reg(I2cBus &w, uint8_t addr, uint8_t reg, uint8_t *p, size_t n)
{
    w.beginTransmission(addr);
    w.write(reg);
    return w.endTransmission(false) == 0 && i2c_read(w, addr, p, n);
}

/// Sensirion's CRC of two bytes (polynomial 0x31, init 0xFF).
inline uint8_t crc8_sht(const uint8_t *p)
{
    uint8_t crc = 0xFF;
    for (int i = 0; i < 2; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b)
            crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x31 : crc << 1);
    }
    return crc;
}

inline bool sensor_init(Sensor &s)
{
    I2cBus &w = bus_of(s.bus);
    switch (s.kind) {
    case BH1750: {
        const uint8_t on = 0x01, cont_h = 0x10;
        return i2c_write(w, s.addr, &on, 1) && i2c_write(w, s.addr, &cont_h, 1);
    }
    case SHT31: {
        const uint8_t periodic_10hz_high[2] = {0x27, 0x37};
        return i2c_write(w, s.addr, periodic_10hz_high, 2);
    }
    case MPU6050: {
        const uint8_t wake[2] = {0x6B, 0x00};
        return i2c_write(w, s.addr, wake, 2);
    }
    case BMP180: {
        uint8_t id = 0, b[22];
        if (!i2c_read_reg(w, s.addr, 0xD0, &id, 1) || id != 0x55)
            return false;
        if (!i2c_read_reg(w, s.addr, 0xAA, b, 22))
            return false;
        // the calibration words are big-endian; 0x0000 or 0xFFFF is a bad read
        for (int i = 0; i < 11; ++i) {
            const uint16_t word = (uint16_t)((b[2 * i] << 8) | b[2 * i + 1]);
            if (word == 0x0000 || word == 0xFFFF)
                return false;
            s.cal[i] = (int16_t)word;
        }
        s.phase = 0;
        s.oss = BMP180_OSS;
        return true;
    }
    }
    return false;
}

/// Reads its fields into `out`; the number of fields, 0 on failure, -1 when it is not done yet
/// (s.next_us says when to come back).
inline int sensor_read(Sensor &s, float *out, uint32_t now_us)
{
    I2cBus &w = bus_of(s.bus);
    switch (s.kind) {
    case BH1750: {
        uint8_t b[2];
        if (!i2c_read(w, s.addr, b, 2))
            return 0;
        out[0] = (float)((b[0] << 8) | b[1]) / 1.2f;
        return 1;
    }
    case SHT31: {
        const uint8_t fetch[2] = {0xE0, 0x00};
        uint8_t b[6];
        if (!i2c_write(w, s.addr, fetch, 2) || !i2c_read(w, s.addr, b, 6))
            return 0;
        if (crc8_sht(b) != b[2] || crc8_sht(b + 3) != b[5])
            return 0;
        out[0] = -45.0f + 175.0f * (float)((b[0] << 8) | b[1]) / 65535.0f;
        out[1] = 100.0f * (float)((b[3] << 8) | b[4]) / 65535.0f;
        return 2;
    }
    case MPU6050: {
        const uint8_t reg = 0x3B;
        uint8_t b[14];
        if (!i2c_write(w, s.addr, &reg, 1) || !i2c_read(w, s.addr, b, 14))
            return 0;
        const auto at = [&b](int i) { return (float)(int16_t)((b[i] << 8) | b[i + 1]); };
        out[0] = at(0) / 16384.0f; // ±2 g
        out[1] = at(2) / 16384.0f;
        out[2] = at(4) / 16384.0f;
        out[3] = at(8) / 131.0f; // ±250 °/s
        out[4] = at(10) / 131.0f;
        out[5] = at(12) / 131.0f;
        return 6;
    }
    case BMP180: { // a temperature, then a pressure, each reading (the datasheet's order)
        switch (s.phase) {
        case 0: { // start the temperature
            s.started_us = now_us;
            const uint8_t cmd[2] = {0xF4, 0x2E};
            if (!i2c_write(w, s.addr, cmd, 2))
                return 0;
            s.phase = 1;
            s.next_us = now_us + BMP180_TEMPERATURE_US;
            return -1;
        }
        case 1: { // read it, start the pressure
            s.phase = 0;
            uint8_t b[2];
            if (!i2c_read_reg(w, s.addr, 0xF6, b, 2))
                return 0;
            s.raw = (b[0] << 8) | b[1];
            const uint8_t cmd[2] = {0xF4, (uint8_t)(0x34 + (s.oss << 6))};
            if (!i2c_write(w, s.addr, cmd, 2))
                return 0;
            s.phase = 2;
            s.next_us = now_us + BMP180_PRESSURE_US[s.oss];
            return -1;
        }
        default: { // read the pressure
            s.phase = 0;
            uint8_t b[3];
            if (!i2c_read_reg(w, s.addr, 0xF6, b, 3))
                return 0;
            const int32_t up = (((int32_t)b[0] << 16) | (b[1] << 8) | b[2]) >> (8 - s.oss);
            float t, p;
            bmp180_compute(s.cal, s.raw, up, s.oss, t, p);
            out[0] = t;
            out[1] = p / 100.0f;                 // hPa
            out[2] = (float)(up << (3 - s.oss)); // raw, on the 19-bit scale (exact in a float)
            return 3;
        }
        }
    }
    }
    return 0;
}

// ------------------------------------------------------------------------------ steppers

static Stepper *the_steppers = nullptr;
static size_t the_steppers_n = 0;

inline void stepper_enable(Stepper &s, bool on)
{
    s.enabled = on;
    if (s.en != NO_PIN)
        digitalWrite(s.en, on == s.en_high ? HIGH : LOW);
}

inline bool stepper_at_home(const Stepper &s)
{
    return s.home != NO_PIN && (digitalRead(s.home) == LOW) == s.home_low;
}

/// The pins and the state at boot (from hy_setup, after the table is filled).
inline void stepper_begin(Stepper &s)
{
    pinMode(s.step, OUTPUT);
    digitalWrite(s.step, LOW);
    pinMode(s.dir, OUTPUT);
    s.dirstate = 1;
    digitalWrite(s.dir, s.dir_invert ? LOW : HIGH);
    if (s.en != NO_PIN)
        pinMode(s.en, OUTPUT);
    stepper_enable(s, s.enabled);
}

/// The timer task: one tick of every stepper.
inline void stepper_tick(void *)
{
    const float dt = STEP_TICK_US / 1e6f;
    for (size_t i = 0; i < the_steppers_n; ++i) {
        Stepper &s = the_steppers[i];
        if (s.zero) {
            s.zero = false;
            s.pos = 0;
            s.target = 0;
            s.m = Motion{};
        }
        if (!s.enabled) {
            s.m = Motion{};
            continue;
        }
        int32_t to_go = s.target - s.pos;
        if (s.off_when_stopped && to_go == 0 && s.m.v == 0) {
            s.off_when_stopped = false;
            stepper_enable(s, false);
            continue;
        }
        // the home switch: no further down; reaching it going down makes it 0
        if (to_go < 0 && stepper_at_home(s)) {
            s.pos = 0;
            if (s.target < 0)
                s.target = 0;
            s.m = Motion{};
            continue;
        }
        const int st = motion_tick(s.m, to_go, s.vmax, s.accel, dt);
        if (!st)
            continue;
        if (st != s.dirstate) {
            s.dirstate = (int8_t)st;
            digitalWrite(s.dir, (st > 0) != s.dir_invert ? HIGH : LOW);
            delayMicroseconds(1); // DIR setup time (DRV8825: 650 ns)
        }
        digitalWrite(s.step, HIGH);
        delayMicroseconds(2); // STEP high time (DRV8825: 1.9 µs)
        digitalWrite(s.step, LOW);
        s.pos = s.pos + st;
    }
}

/// Failsafe: brake as hard as the acceleration allows, then switch the driver off.
inline void stepper_halt(Stepper &s)
{
    const float v = s.m.v;
    int32_t stop = 0;
    if (s.accel > 0)
        stop = (int32_t)(v * v / (2 * s.accel) + 0.5f);
    s.target = s.pos + (v > 0 ? stop : v < 0 ? -stop : 0);
    s.off_when_stopped = s.en != NO_PIN;
}

inline void steppers_start(Stepper *st, size_t n)
{
    the_steppers = st;
    the_steppers_n = n;
    if (!n)
        return;
#ifdef HYLINK_STM32
    // TIM11: no pin's PWM is on it (STM32duino gives PB9 TIM4 first)
    HardwareTimer *t = new HardwareTimer(TIM11);
    t->setOverflow(STEP_TICK_US, MICROSEC_FORMAT);
    t->attachInterrupt([] { stepper_tick(nullptr); });
    t->resume();
#elif defined(HYLINK_RP2)
    // the SDK's alarm pool: the tick in an interrupt, every STEP_TICK_US from the last start
    static repeating_timer_t timer;
    add_repeating_timer_us(
        -(int64_t)STEP_TICK_US,
        [](repeating_timer_t *) {
            stepper_tick(nullptr);
            return true;
        },
        nullptr, &timer);
#else
    esp_timer_create_args_t args = {};
    args.callback = stepper_tick;
    args.name = "hylink-steps";
    esp_timer_handle_t t;
    if (esp_timer_create(&args, &t) == ESP_OK)
        esp_timer_start_periodic(t, STEP_TICK_US);
#endif
}

// ------------------------------------------------------------------------------ bridge ADCs

/// Clocks a reading out (DOUT low: it is ready): 24 bits, MSB first, then the pulses that pick
/// the next input. SCK high longer than 60 µs powers the chip down, so nothing may come between.
inline int32_t bridge_clock_out(Bridge &b)
{
    uint32_t v = 0;
#if defined(HYLINK_STM32) || defined(HYLINK_RP2)
    noInterrupts();
#else
    static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    portENTER_CRITICAL(&mux);
#endif
    for (uint8_t i = 0; i < b.pulses; ++i) {
        digitalWrite(b.sck, HIGH);
        delayMicroseconds(1);
        if (i < 24)
            v = (v << 1) | (digitalRead(b.dout) ? 1u : 0u);
        digitalWrite(b.sck, LOW);
        delayMicroseconds(1);
    }
#if defined(HYLINK_STM32) || defined(HYLINK_RP2)
    interrupts();
#else
    portEXIT_CRITICAL(&mux);
#endif
    return (int32_t)v;
}

/// 24 bits of two's complement as an int32.
inline int32_t bridge_sign(uint32_t v)
{
    v &= 0xFFFFFFu;
    if (v & 0x800000u)
        v |= 0xFF000000u;
    return (int32_t)v;
}

#ifdef HYLINK_RP2
inline PIO bridge_pio(const Bridge &b)
{
    return pio_get_instance((uint)b.sm / 4u);
}

/// A state machine for the bridge program: false if none is free.
inline bool bridge_pio_start(Bridge &b)
{
    PIO pio;
    uint sm, off;
    const uint8_t len = sizeof bridge_pio_code / sizeof bridge_pio_code[0];
    if (!pio_claim(PIO_BRIDGE, bridge_pio_code, len, pio, sm, off))
        return false;
    {
        const uint i = pio_get_index(pio);
        pio_sm_config c = pio_get_default_sm_config();
        sm_config_set_wrap(&c, off, off + len - 1u);
        sm_config_set_sideset(&c, 1, false, false);
        sm_config_set_sideset_pins(&c, b.sck);
        sm_config_set_in_pins(&c, b.dout);
        sm_config_set_in_shift(&c, false, false, 32); // left: MSB first; pushed by the program
        sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
        sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (float)BRIDGE_PIO_HZ);
        pio_sm_set_pins_with_mask(pio, (uint)sm, 0, 1u << b.sck); // SCK low: awake
        pio_sm_set_consecutive_pindirs(pio, (uint)sm, b.sck, 1, true);
        pio_sm_set_consecutive_pindirs(pio, (uint)sm, b.dout, 1, false);
        pio_gpio_init(pio, b.sck);
        pio_gpio_init(pio, b.dout);
        gpio_disable_pulls(b.dout); // DOUT is driven by the chip
        pio_sm_init(pio, (uint)sm, off, &c);
        // the extra pulses − 1 into OSR, kept there (`mov y, osr` does not empty it): through X,
        // the TX FIFO being joined to the RX one
        pio_sm_exec(pio, (uint)sm, pio_encode_set(pio_x, (uint)(b.pulses - 25)));
        pio_sm_exec(pio, (uint)sm, pio_encode_mov(pio_osr, pio_x));
        pio_sm_set_enabled(pio, (uint)sm, true);
        b.sm = (int8_t)(i * 4 + (uint)sm);
    }
    return true;
}
#endif

/// Whether a reading is there to take.
inline bool bridge_ready(Bridge &b)
{
#ifdef HYLINK_RP2
    if (b.sm >= 0)
        return !pio_sm_is_rx_fifo_empty(bridge_pio(b), (uint)b.sm % 4u);
#endif
    return digitalRead(b.dout) == LOW;
}

/// Takes the reading (bridge_ready said it is there).
inline int32_t bridge_read(Bridge &b)
{
#ifdef HYLINK_RP2
    if (b.sm >= 0)
        return bridge_sign(pio_sm_get(bridge_pio(b), (uint)b.sm % 4u));
#endif
    return bridge_sign((uint32_t)bridge_clock_out(b));
}

inline void bridge_begin(Bridge &b)
{
    b.waiting_ms = millis();
#ifdef HYLINK_RP2
    b.sm = -1;
    if (bridge_pio_start(b))
        return;
    // no state machine free: by the CPU, as on the other chips
#endif
    pinMode(b.dout, INPUT);
    pinMode(b.sck, OUTPUT);
    digitalWrite(b.sck, LOW); // awake
}

// ------------------------------------------------------------------------------ the loop

inline void serial_write(const uint8_t *p, size_t n)
{
    Serial.write(p, n);
}

inline void text(const char *s)
{
    Frame f(T_TEXT, serial_write);
    f.bytes(s, strlen(s));
    f.flush();
}

// ------------------------------------------------------------------------------ MH-Z19B

constexpr uint32_t MHZ19_ANSWER_MS = 300; // an answer is there in about 20
constexpr uint32_t MHZ19_GAP_MS = 100;    // after a command that is not answered
constexpr uint8_t MHZ19_FAILS_MAX = 3;    // then it is taken as gone
/// The datasheet's preheat time. The sensor has no flag for it, and when it got its power is not
/// known here: counted from its first answer (it answers while it warms up too).
constexpr uint32_t MHZ19_WARM_MS = 180000;

/// One pass, never waiting. The range and the ABC are sent once the sensor answers (it may start
/// later than the board, or lose its power).
template <class F>
inline void mhz19_step(Mhz19 &s, uint32_t now_ms, F &out)
{
    if (s.waiting) {
        while (s.waiting && s.port->available() > 0) {
            if (!s.reply.feed((uint8_t)s.port->read()))
                continue;
            s.waiting = false;
            s.fails = 0;
            if (!s.ok) {
                s.ok = true;
                s.to_set = 2;
                s.warm = false;
                s.ok_ms = now_ms;
            }
            if (now_ms - s.ok_ms >= MHZ19_WARM_MS)
                s.warm = true;
            // before the values, so that a gate it opens lets this one through; every time: the
            // engine may have come since
            out.fsample(s.ch_ready, s.warm ? 1.0f : 0.0f);
            out.fsample(s.ch_co2, (float)s.reply.co2());
            out.fsample(s.ch_temperature, (float)s.reply.temperature());
        }
        if (!s.waiting || now_ms - s.asked_ms < MHZ19_ANSWER_MS)
            return;
        s.waiting = false;
        if (s.fails < MHZ19_FAILS_MAX && ++s.fails == MHZ19_FAILS_MAX)
            s.ok = false;
        if (!s.ok)
            out.fsample(s.ch_ready, 0.0f);
        if (!s.ok && (s.complained_ms == 0 || now_ms - s.complained_ms > 5000)) {
            s.complained_ms = now_ms | 1;
            char msg[48];
            snprintf(msg, sizeof msg, "MH-Z19B on UART %u: no answer", s.uart);
            text(msg);
        }
        return;
    }
    uint8_t f[MHZ19_FRAME];
    if (s.ok && (s.to_set || s.calibrate)) {
        if (now_ms - s.asked_ms < MHZ19_GAP_MS)
            return;
        if (s.to_set == 2) {
            mhz19_command(f, MHZ19_RANGE, 0, s.range);
            s.to_set = 1;
        } else if (s.to_set == 1) {
            mhz19_command(f, MHZ19_ABC, s.abc ? 0xA0 : 0x00);
            s.to_set = 0;
        } else {
            mhz19_command(f, MHZ19_ZERO);
            s.calibrate = false;
            text("MH-Z19B: calibrated, the air now is 400 ppm");
        }
        s.port->write(f, sizeof f);
        s.asked_ms = now_ms;
        if ((int32_t)(s.next_ms - (now_ms + MHZ19_GAP_MS)) < 0)
            s.next_ms = now_ms + MHZ19_GAP_MS;
        return;
    }
    if ((int32_t)(now_ms - s.next_ms) < 0)
        return;
    s.next_ms = now_ms + s.period_ms;
    while (s.port->available() > 0) // whatever came unasked
        s.port->read();
    s.reply.n = 0;
    mhz19_command(f, MHZ19_READ);
    s.port->write(f, sizeof f);
    s.asked_ms = now_ms;
    s.waiting = true;
}

/// A random number of this boot: the engine tells a reboot from a reconnection by it.
static uint32_t boot_id = 0;

#ifdef HYLINK_STM32
/// From RCC_CSR, read once at boot and cleared (a power-on also sets BOR and PIN: tested first).
inline uint8_t reset_reason()
{
    static int reason = -1;
    if (reason >= 0)
        return (uint8_t)reason;
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_LPWRRST))
        reason = 6;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) || __HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST))
        reason = 5;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST))
        reason = 3;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PORRST))
        reason = 1;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_BORRST))
        reason = 7;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST))
        reason = 2;
    else
        reason = 0;
    __HAL_RCC_CLEAR_RESET_FLAGS();
    return (uint8_t)reason;
}

/// No RNG on the F411: the noise of the temperature sensor's ADC, the cycle counter, the chip's id.
inline uint32_t random_boot_id()
{
    uint32_t h = 2166136261u ^ HAL_GetUIDw0() ^ HAL_GetUIDw1() ^ HAL_GetUIDw2();
    for (int i = 0; i < 32; ++i) {
#ifdef ATEMP
        h = (h ^ (uint32_t)analogRead(ATEMP)) * 16777619u;
#endif
        h = (h ^ SysTick->VAL ^ micros()) * 16777619u;
    }
    return h;
}
#elif defined(HYLINK_RP2)
inline uint8_t reset_reason()
{
    switch (rp2040.getResetReason()) {
    case RP2040::PWRON_RESET:
        return 1;
    case RP2040::RUN_PIN_RESET:
    case RP2040::DEBUG_RESET:
        return 2;
    case RP2040::SOFT_RESET:
        return 3;
    case RP2040::WDT_RESET:
        return 5;
    case RP2040::BROWNOUT_RESET:
        return 7;
    default:
        return 0;
    }
}

inline uint32_t random_boot_id()
{
    return get_rand_32();
}
#else
inline uint8_t reset_reason()
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
        return 1;
    case ESP_RST_EXT:
        return 2;
    case ESP_RST_SW:
        return 3;
    case ESP_RST_PANIC:
        return 4;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
        return 5;
    case ESP_RST_DEEPSLEEP:
        return 6;
    case ESP_RST_BROWNOUT:
        return 7;
    default:
        return 0;
    }
}

inline uint32_t random_boot_id()
{
    return esp_random();
}
#endif

inline void send_info(const Firmware &fw)
{
    Frame f(T_INFO, serial_write);
    f.u8(VERSION);
    f.u32(fw.hash);
    f.u8(fw.channels);
    f.u32(boot_id);
    f.u8(reset_reason());
    f.flush(true);
}

#ifdef HYLINK_STM32
/// VDDA in millivolts from the internal reference and its factory calibration.
inline uint32_t vdda_mv()
{
#if defined(AVREF) && defined(__LL_ADC_CALC_VREFANALOG_VOLTAGE)
    return __LL_ADC_CALC_VREFANALOG_VOLTAGE(analogRead(AVREF), LL_ADC_RESOLUTION_12B);
#else
    return 3300;
#endif
}

inline uint32_t analog(const AnalogIn &a)
{
    const uint32_t raw = (uint32_t)analogRead(a.gpio);
    return a.millivolts ? raw * vdda_mv() / 4095u : raw;
}

inline uint32_t touch(uint8_t)
{
    return 0; // no touch pins
}
#elif defined(HYLINK_RP2)
/// 0..ADC_VREF (3.3 V on the Pico through a filter, not measured).
inline uint32_t analog(const AnalogIn &a)
{
    const uint32_t raw = (uint32_t)analogRead(a.gpio);
    return a.millivolts ? raw * 3300u / 4095u : raw;
}

inline uint32_t touch(uint8_t)
{
    return 0; // no touch pins
}
#else
inline uint32_t analog(const AnalogIn &a)
{
    return a.millivolts ? (uint32_t)analogReadMilliVolts(a.gpio) : (uint32_t)analogRead(a.gpio);
}

inline uint32_t touch(uint8_t gpio)
{
    return touchRead(gpio);
}
#endif

/// Every input now (after HELLO): the engine starts from the board's state.
inline void send_all(Firmware &fw)
{
    Frame v(T_VALUES, serial_write);
    for (size_t i = 0; i < fw.din_n; ++i)
        v.sample(fw.din[i].ch, fw.din[i].stable);
    for (size_t i = 0; i < fw.ain_n; ++i)
        v.sample(fw.ain[i].ch, analog(fw.ain[i]));
    for (size_t i = 0; i < fw.tin_n; ++i)
        v.sample(fw.tin[i].ch, touch(fw.tin[i].gpio));
    for (size_t i = 0; i < fw.steppers_n; ++i) {
        Stepper &s = fw.steppers[i];
        s.sent = s.pos;
        s.sent_any = true;
        v.sample(s.ch_position, (uint32_t)s.sent);
    }
    v.flush();
}

inline void run_setup(Firmware &fw)
{
#ifdef HYLINK_STM32
    analogReadResolution(12);
    reset_reason(); // before anything resets the flags
#endif
#ifdef HYLINK_RP2
    analogReadResolution(12);
#endif
    boot_id = random_boot_id() | 1; // never 0 (0: unknown)
#ifdef HYLINK_ESP32
    Serial.setRxBufferSize(1024);
    // ESP-IDF's own log goes to the same UART: a sensor not answering ("I2C transaction
    // failed") would break the frames and take the loop's time
    esp_log_level_set("*", ESP_LOG_NONE);
#endif
    Serial.begin(fw.baud);
    fw.setup();
    const uint32_t now_ms = millis();
    for (size_t i = 0; i < fw.din_n; ++i) {
        DigitalIn &d = fw.din[i];
        d.stable = d.last = (uint8_t)(digitalRead(d.gpio) ^ (d.invert ? 1 : 0));
        d.changed_ms = now_ms;
    }
    for (size_t i = 0; i < fw.sensors_n; ++i) {
        fw.sensors[i].ok = sensor_init(fw.sensors[i]);
        fw.sensors[i].tried_ms = millis() | 1;
    }
    steppers_start(fw.steppers, fw.steppers_n);
    const uint8_t zero = 0; // ends whatever the boot ROM left on the line
    Serial.write(&zero, 1);
    send_info(fw);
}

inline void run_loop(Firmware &fw)
{
    static Parser parser;
    static bool link_up = false; // a frame came from the engine, and the failsafe did not fire
    static uint32_t heard_ms = 0;
    while (Serial.available() > 0) {
        parser.feed((uint8_t)Serial.read(), [&fw](uint8_t type, const uint8_t *p, size_t n) {
            link_up = true;
            heard_ms = millis();
            if (type == T_HELLO) {
                send_info(fw);
                send_all(fw);
            } else if (type == T_SET) {
                each_sample(p, n, [&fw](uint8_t ch, uint32_t v) { fw.set(ch, v); });
            } else if (type == T_PING) {
                Frame(T_PONG, serial_write).flush(true);
            }
        });
    }
    const uint32_t now_us = micros(), now_ms = millis();
    if (link_up && fw.failsafe_ms && now_ms - heard_ms > fw.failsafe_ms) {
        link_up = false; // once, until the engine is heard again
        fw.failsafe();
        text("no word from the engine: failsafe");
    }
    Frame v(T_VALUES, serial_write);
    for (size_t i = 0; i < fw.din_n; ++i) {
        DigitalIn &d = fw.din[i];
        const uint8_t x = (uint8_t)(digitalRead(d.gpio) ^ (d.invert ? 1 : 0));
        if (x != d.last) {
            d.last = x;
            d.changed_ms = now_ms;
        } else if (x != d.stable && now_ms - d.changed_ms >= d.debounce_ms) {
            d.stable = x;
            v.sample(d.ch, x);
        }
    }
    for (size_t i = 0; i < fw.ain_n; ++i) {
        AnalogIn &a = fw.ain[i];
        if ((int32_t)(now_us - a.next_us) >= 0) {
            a.next_us = now_us + a.period_us;
            v.sample(a.ch, analog(a));
        }
    }
    for (size_t i = 0; i < fw.tin_n; ++i) {
        TouchIn &t = fw.tin[i];
        if ((int32_t)(now_us - t.next_us) >= 0) {
            t.next_us = now_us + t.period_us;
            v.sample(t.ch, touch(t.gpio));
        }
    }
    for (size_t i = 0; i < fw.steppers_n; ++i) {
        Stepper &s = fw.steppers[i];
        if ((int32_t)(now_us - s.next_us) < 0)
            continue;
        s.next_us = now_us + s.period_us;
        const int32_t p = s.pos;
        if (s.sent_any && p == s.sent)
            continue;
        s.sent = p;
        s.sent_any = true;
        v.sample(s.ch_position, (uint32_t)p);
    }
    for (size_t i = 0; i < fw.bridges_n; ++i) {
        Bridge &b = fw.bridges[i];
        if (!bridge_ready(b)) { // no reading yet: looked at again on the next pass
            if (now_ms - b.waiting_ms > 1000 &&
                (b.complained_ms == 0 || now_ms - b.complained_ms > 5000)) {
                b.complained_ms = now_ms | 1;
                char msg[56];
                snprintf(msg, sizeof msg, "bridge ADC (DOUT %u, SCK %u): no reading", b.dout,
                         b.sck);
                text(msg);
            }
            continue;
        }
        const int32_t x = bridge_read(b); // every one: the chip keeps only the last
        b.waiting_ms = now_ms;
        if (!b.primed) { // the first one is of the chip's input at power-up
            b.primed = true;
            b.next_us = now_us;
            continue;
        }
        if (b.tare_next) { // this one is 0, and those before it are dropped
            b.tare_next = false;
            b.tare = x;
            b.sum = 0;
            b.n = 0;
        }
        b.sum += x;
        ++b.n;
        // due (an eighth of the period early: a value each reading when the rate is the
        // chip's, though its clock is a little fast or slow); the schedule keeps the average
        // rate where the chip's is not a multiple of it
        if ((int32_t)(now_us - (b.next_us - b.period_us / 8)) < 0)
            continue;
        const int64_t mean = (b.sum + (b.sum >= 0 ? b.n / 2 : -(int64_t)(b.n / 2))) / b.n;
        v.sample(b.ch_value, (uint32_t)(int32_t)(mean - b.tare));
        b.sum = 0;
        b.n = 0;
        b.next_us += b.period_us;
        if ((int32_t)(now_us - b.next_us) >= 0) // fell behind: from now
            b.next_us = now_us + b.period_us;
    }
    v.flush();
    Frame f(T_FLOATS, serial_write);
    for (size_t i = 0; i < fw.sensors_n; ++i) {
        Sensor &s = fw.sensors[i];
        if ((int32_t)(now_us - s.next_us) < 0)
            continue;
        if (s.phase == 0)
            s.started_us = now_us;
        s.next_us = now_us + s.period_us;
        float out[8];
        if (!s.ok) {
            if (s.tried_ms != 0 && now_ms - s.tried_ms < 1000)
                continue;
            s.tried_ms = now_ms | 1;
            s.ok = sensor_init(s);
        }
        const int n = s.ok ? sensor_read(s, out, now_us) : 0;
        if (n < 0) // in progress: sensor_read set next_us
            continue;
        if (n > 0) { // the period from the start of the reading; the next one now if it took longer
            const uint32_t due = s.started_us + s.period_us;
            s.next_us = (int32_t)(due - now_us) > 0 ? due : now_us;
        }
        if (n == 0) {
            s.phase = 0;
            if (s.failed < 0xFFFF)
                ++s.failed;
            if (s.ok && ++s.fails < SENSOR_FAILS_MAX) {
                // a glitch: the reading again at the rate
            } else {
                s.ok = false;
                s.fails = 0;
                s.tried_ms = now_ms | 1; // not answering: the next try in a second
            }
            if (now_ms - s.complained_ms > 5000 || s.complained_ms == 0) {
                s.complained_ms = now_ms | 1;
                char msg[64];
                if (s.ok)
                    snprintf(msg, sizeof msg, "sensor at 0x%02X on bus %u: %u readings failed",
                             s.addr, s.bus, (unsigned)s.failed);
                else
                    snprintf(msg, sizeof msg, "sensor at 0x%02X on bus %u: no answer", s.addr,
                             s.bus);
                text(msg);
                s.failed = 0;
            }
            continue;
        }
        s.fails = 0;
        for (int k = 0; k < n; ++k)
            f.fsample((uint8_t)(s.ch + k), out[k]);
    }
    for (size_t i = 0; i < fw.co2s_n; ++i)
        mhz19_step(fw.co2s[i], now_ms, f);
    f.flush();
}

} // namespace hylink
#endif // ARDUINO
