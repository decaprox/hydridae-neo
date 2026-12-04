// hylink: the board side of the link between Hydridae and an ESP32 over the USB serial port.
// The engine side and the frame format: src/esp32/include/hy/esp32/wire.hpp (both must agree).
//
// The engine generates a firmware (main.cpp) that fills the tables below from the patch's
// `esp32` node and calls hylink::run(). Without ARDUINO only the codec is compiled (host tests).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace hylink {

constexpr uint8_t VERSION = 1;
constexpr size_t MAX_FRAME = 512; // decoded

enum : uint8_t {
    T_HELLO = 0x01,
    T_SET = 0x02,
    T_INFO = 0x81,
    T_VALUES = 0x82,
    T_FLOATS = 0x83,
    T_TEXT = 0x84,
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

} // namespace hylink

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>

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

enum SensorKind : uint8_t { BH1750, SHT31, MPU6050 };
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
    void (*setup)();                     // pin modes, buses, initial outputs
    void (*set)(uint8_t ch, uint32_t v); // a SET sample
};

// ------------------------------------------------------------------------------ outputs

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

/// A servo pulse in microseconds on a 50 Hz, 16-bit channel.
inline void servo_write(uint8_t gpio, uint8_t ledc, uint32_t us)
{
    pwm_write(gpio, ledc, (uint32_t)((uint64_t)us * 65535u / 20000u));
}

// ------------------------------------------------------------------------------ sensors

inline TwoWire &bus_of(uint8_t bus)
{
    return bus ? Wire1 : Wire;
}

inline bool i2c_write(TwoWire &w, uint8_t addr, const uint8_t *p, size_t n)
{
    w.beginTransmission(addr);
    w.write(p, n);
    return w.endTransmission() == 0;
}

inline bool i2c_read(TwoWire &w, uint8_t addr, uint8_t *p, size_t n)
{
    if (w.requestFrom((uint16_t)addr, (uint8_t)n) != n)
        return false;
    for (size_t i = 0; i < n; ++i)
        p[i] = (uint8_t)w.read();
    return true;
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
    TwoWire &w = bus_of(s.bus);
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
    }
    return false;
}

/// Reads its fields into `out`; the number of fields, 0 on failure.
inline int sensor_read(Sensor &s, float *out)
{
    TwoWire &w = bus_of(s.bus);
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
    }
    return 0;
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

inline void send_info(const Firmware &fw)
{
    Frame f(T_INFO, serial_write);
    f.u8(VERSION);
    f.u32(fw.hash);
    f.u8(fw.channels);
    f.flush(true);
}

inline uint32_t analog(const AnalogIn &a)
{
    return a.millivolts ? (uint32_t)analogReadMilliVolts(a.gpio) : (uint32_t)analogRead(a.gpio);
}

/// Every input now (after HELLO): the engine starts from the board's state.
inline void send_all(Firmware &fw)
{
    Frame v(T_VALUES, serial_write);
    for (size_t i = 0; i < fw.din_n; ++i)
        v.sample(fw.din[i].ch, fw.din[i].stable);
    for (size_t i = 0; i < fw.ain_n; ++i)
        v.sample(fw.ain[i].ch, analog(fw.ain[i]));
    for (size_t i = 0; i < fw.tin_n; ++i)
        v.sample(fw.tin[i].ch, touchRead(fw.tin[i].gpio));
    v.flush();
}

inline void run_setup(Firmware &fw)
{
    Serial.setRxBufferSize(1024);
    Serial.begin(fw.baud);
    fw.setup();
    const uint32_t now_ms = millis();
    for (size_t i = 0; i < fw.din_n; ++i) {
        DigitalIn &d = fw.din[i];
        d.stable = d.last = (uint8_t)(digitalRead(d.gpio) ^ (d.invert ? 1 : 0));
        d.changed_ms = now_ms;
    }
    for (size_t i = 0; i < fw.sensors_n; ++i)
        fw.sensors[i].ok = sensor_init(fw.sensors[i]);
    const uint8_t zero = 0; // ends whatever the boot ROM left on the line
    Serial.write(&zero, 1);
    send_info(fw);
}

inline void run_loop(Firmware &fw)
{
    static Parser parser;
    while (Serial.available() > 0) {
        parser.feed((uint8_t)Serial.read(), [&fw](uint8_t type, const uint8_t *p, size_t n) {
            if (type == T_HELLO) {
                send_info(fw);
                send_all(fw);
            } else if (type == T_SET) {
                each_sample(p, n, [&fw](uint8_t ch, uint32_t v) { fw.set(ch, v); });
            }
        });
    }
    const uint32_t now_us = micros(), now_ms = millis();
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
            v.sample(t.ch, touchRead(t.gpio));
        }
    }
    v.flush();
    Frame f(T_FLOATS, serial_write);
    for (size_t i = 0; i < fw.sensors_n; ++i) {
        Sensor &s = fw.sensors[i];
        if ((int32_t)(now_us - s.next_us) < 0)
            continue;
        s.next_us = now_us + s.period_us;
        float out[8];
        const int n = s.ok || (s.ok = sensor_init(s)) ? sensor_read(s, out) : 0;
        if (n == 0) {
            s.ok = false;
            if (now_ms - s.complained_ms > 5000 || s.complained_ms == 0) {
                s.complained_ms = now_ms | 1;
                char msg[48];
                snprintf(msg, sizeof msg, "sensor at 0x%02X on bus %u: no answer", s.addr, s.bus);
                text(msg);
            }
            continue;
        }
        for (int k = 0; k < n; ++k)
            f.fsample((uint8_t)(s.ch + k), out[k]);
    }
    f.flush();
}

} // namespace hylink
#endif // ARDUINO
