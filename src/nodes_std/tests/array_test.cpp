// Array nodes, `waveform`, `collect`, `ring` and the binary codec: a port of the relevant tests of
// rust:crates/hy-nodes-std/tests/math.rs and of the unit tests of array.rs and bin.rs.
#include <cmath>
#include <numbers>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "signal.hpp"

using namespace hy;
using namespace hy::nodes_std;
using hy::testing::Harness;
using hy::testing::Probe;

namespace {

Harness h()
{
    return Harness(make_registry());
}
Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}
Value arr(std::vector<double> v)
{
    return Value::array(Array::f64(std::move(v)));
}
Value wave(std::vector<double> v, double dt)
{
    return Value::waveform(Waveform{Timestamp{1000}, dt, std::nullopt, Array::f64(std::move(v))});
}
std::vector<double> floats(const Value &v)
{
    const auto s = samples(v);
    REQUIRE(s.has_value());
    return s->first;
}
bool close(double a, double b)
{
    return std::fabs(a - b) < 1e-9;
}
const Waveform &as_wave(const Value &v)
{
    REQUIRE(v.get_if<WaveformPtr>() != nullptr);
    return **v.get_if<WaveformPtr>();
}

} // namespace

TEST_CASE("array nodes", "[array]")
{
    Harness hh = h();
    const std::vector<double> x{1.0, 3.0, 2.0, 5.0, 4.0};
    std::vector<NodeId> nodes;
    for (const char *t : {"array.len", "array.get -1", "array.slice 1 3", "array.resample 9",
                          "array.integ", "array.tolist"})
        nodes.push_back(hh.add(t));
    std::vector<Probe> p;
    for (const NodeId n : nodes)
        p.push_back(hh.probe(n, 0));
    for (const NodeId n : nodes)
        hh.send(n, 0, arr(x));
    REQUIRE(p[0].take() == std::vector<Value>{I(5)});
    REQUIRE(p[1].take() == std::vector<Value>{F(4.0)});
    REQUIRE(floats(p[2].take()[0]) == std::vector<double>{3.0, 2.0});
    REQUIRE(floats(p[3].take()[0]) ==
            std::vector<double>{1.0, 2.0, 3.0, 2.5, 2.0, 3.5, 5.0, 4.5, 4.0});
    REQUIRE(floats(p[4].take()[0]) == std::vector<double>{0.0, 2.0, 4.5, 8.0, 12.5});
    REQUIRE(p[5].take()[0] == Value::list({F(1), F(3), F(2), F(5), F(4)}));

    const NodeId st = hh.add("array.stats");
    const Probe means = hh.probe(st, 0), maxs = hh.probe(st, 3);
    hh.send(st, 0, Value::list({I(2), I(4)}));
    REQUIRE(means.take() == std::vector<Value>{F(3.0)});
    REQUIRE(maxs.take() == std::vector<Value>{F(4.0)});

    const NodeId pk = hh.add("array.peaks @threshold 2.5");
    const Probe pos = hh.probe(pk, 0);
    hh.send(pk, 0, wave(x, 0.1));
    const auto positions = floats(pos.take()[0]);
    REQUIRE(positions.size() == 2);
    REQUIRE(close(positions[0], 0.1));
    REQUIRE(close(positions[1], 0.3));

    const NodeId s = hh.add("array.slice 2");
    const Probe o = hh.probe(s, 0);
    hh.send(s, 0, wave(x, 0.5));
    const Value sv = o.take()[0];
    REQUIRE(as_wave(sv).t0 == Timestamp{1'000 + 1'000'000'000});
}

TEST_CASE("array: indices, errors, the last data on bang", "[array]")
{
    Harness hh = h();
    const NodeId g = hh.add("array.get 9");
    const Probe o = hh.probe(g, 0);
    hh.bang(g); // no data yet: nothing, silently
    REQUIRE_FALSE(hh.error(g).has_value());
    hh.send(g, 0, arr({1, 2}));
    REQUIRE(*hh.error(g) == "index 9 out of range (length 2)");
    hh.send(g, 1, I(-3));
    hh.send(g, 0, arr({1, 2}));
    REQUIRE(*hh.error(g) == "index -3 out of range (length 2)");
    hh.send(g, 1, I(-2));
    hh.bang(g); // repeats the last data with the new index
    REQUIRE(o.take() == std::vector<Value>{F(1)});
    REQUIRE_FALSE(hh.error(g).has_value());
    hh.send(g, 0, I(5)); // a scalar is not an array
    REQUIRE(*hh.error(g) == "expected an array, waveform or list of numbers, got int");
    hh.send(g, 0, Value::list({}));
    REQUIRE(*hh.error(g) == "expected an array, waveform or list of numbers, got list");
    hh.send(g, 0, Value::array(Array::i64({7, 8}))); // integer arrays work too
    REQUIRE(o.take() == std::vector<Value>{F(7)});

    const NodeId sl = hh.add("array.slice -3 -1");
    const Probe so = hh.probe(sl, 0);
    hh.send(sl, 0, arr({1, 2, 3, 4, 5}));
    REQUIRE(floats(so.take()[0]) == std::vector<double>{3, 4});
    hh.send(sl, 1, I(100)); // clamped
    hh.send(sl, 2, I(1));   // end before start: empty
    hh.send(sl, 0, arr({1, 2, 3}));
    REQUIRE(floats(so.take()[0]).empty());
    hh.send(sl, 1, Value::symbol("x"));
    REQUIRE(*hh.error(sl) == "inlet 1 `start` expects number, got symbol");
    REQUIRE(*hh.error(hh.add("array.get x")) ==
            "cannot create `array.get x`: argument 1 must be a number, got `x`");
}

TEST_CASE("array: resample, deriv, stats, empty arrays", "[array]")
{
    Harness hh = h();
    const NodeId rs = hh.add("array.resample 3");
    const Probe ro = hh.probe(rs, 0);
    hh.send(rs, 0, wave({0, 10}, 1.0));
    const Value v = ro.take()[0];
    REQUIRE(floats(v) == std::vector<double>{0, 5, 10});
    REQUIRE(as_wave(v).dt == 0.5);
    hh.send(rs, 0, Value::array(Array::f64({})));
    REQUIRE(*hh.error(rs) == "empty array");

    const NodeId d = hh.add("array.deriv");
    const Probe dout = hh.probe(d, 0);
    hh.send(d, 0, arr({0, 1, 4, 9}));
    REQUIRE(floats(dout.take()[0]) == std::vector<double>{1, 2, 4, 5});
    hh.send(d, 0, arr({3}));
    REQUIRE(floats(dout.take()[0]) == std::vector<double>{0});

    const NodeId st = hh.add("array.stats");
    hh.send(st, 0, Value::array(Array::f64({})));
    REQUIRE(*hh.error(st) == "empty array");
    // outputs go right to left
    const NodeId s2 = hh.add("array.stats");
    for (int i = 0; i < 5; ++i)
        hh.probe_labeled(s2, i, std::to_string(i));
    (void)hh.journal(); // forget what the earlier probes saw
    hh.send(s2, 0, arr({1, 2, 3}));
    std::string order;
    for (const auto &[label, val] : hh.journal())
        order += label;
    REQUIRE(order == "43210");
}

TEST_CASE("fft of a waveform", "[array]")
{
    Harness hh = h();
    const NodeId f = hh.add("array.fft @window none");
    const Probe o = hh.probe(f, 0);
    const double fs = 1000.0;
    std::vector<double> x;
    for (int i = 0; i < 1000; ++i)
        x.push_back(2.0 * std::sin(2.0 * std::numbers::pi * 50.0 * i / fs));
    hh.send(f, 0, wave(x, 1.0 / fs));
    const Value spec = o.take()[0];
    REQUIRE(close(as_wave(spec).dt, 1.0)); // 1 Hz per bin
    const auto s = floats(spec);
    REQUIRE(s.size() == 501);
    const auto peak = std::ranges::max_element(s);
    REQUIRE(peak - s.begin() == 50);
    REQUIRE(std::fabs(*peak - 2.0) < 1e-6);
}

TEST_CASE("fft: windows, decibels, any length, errors", "[array]")
{
    Harness hh = h();
    // the spectrum of a sine of amplitude 3 (8 Hz, 128 samples): bin 8 holds 3
    std::vector<double> x;
    for (int i = 0; i < 128; ++i)
        x.push_back(3.0 * std::sin(2.0 * std::numbers::pi * 8.0 * i / 128.0));
    const NodeId f = hh.add("array.fft @window none");
    const Probe o = hh.probe(f, 0);
    hh.send(f, 0, arr(x));
    const auto s = floats(o.take()[0]);
    REQUIRE(s.size() == 65);
    REQUIRE(std::fabs(s[8] - 3.0) < 1e-9);
    REQUIRE(s[3] < 1e-9);

    // hann keeps the amplitude of a bin-centred sine within a few percent
    const NodeId hn = hh.add("array.fft");
    const Probe ho = hh.probe(hn, 0);
    hh.send(hn, 0, arr(x));
    REQUIRE(std::fabs(floats(ho.take()[0])[8] - 3.0) < 0.1);

    // decibels, and the unit of a waveform
    const NodeId db = hh.add("array.fft @window none @db");
    const Probe dbo = hh.probe(db, 0);
    hh.send(db, 0, wave(x, 0.5));
    const Value dv = dbo.take()[0];
    REQUIRE(as_wave(dv).unit == Symbol::intern("dB"));
    REQUIRE(std::fabs(floats(dv)[8] - 20.0 * std::log10(3.0)) < 1e-6);

    // a length that is not a power of two works (pocketfft): 12 samples, a sine in bin 3
    std::vector<double> y;
    for (int i = 0; i < 12; ++i)
        y.push_back(std::sin(2.0 * std::numbers::pi * 3.0 * i / 12.0));
    hh.send(f, 0, arr(y));
    const auto sy = floats(o.take()[0]);
    REQUIRE(sy.size() == 7);
    REQUIRE(std::fabs(sy[3] - 1.0) < 1e-9);

    hh.send(f, 0, arr({1}));
    REQUIRE(*hh.error(f) == "need at least 2 samples");
    REQUIRE(*hh.error(hh.add("array.fft @window kaiser")) ==
            "cannot create `array.fft @window kaiser`: unknown window `kaiser` (none, hann, "
            "hamming, blackman)");
    for (const char *w : {"hamming", "blackman", "rect", "hann"})
        REQUIRE(hh.engine.node_error(hh.add(std::string("array.fft @window ") + w)) == nullptr);
}

TEST_CASE("peaks", "[array]")
{
    Harness hh = h();
    const std::vector<double> x{0.0, 1.0, 0.0, 5.0, 4.9, 6.0, 0.0, 2.0, 0.0};
    const NodeId a = hh.add("array.peaks @threshold 1.5");
    const Probe pa = hh.probe(a, 0), va = hh.probe(a, 1);
    hh.send(a, 0, arr(x));
    REQUIRE(floats(pa.take()[0]) == std::vector<double>{3, 5, 7});
    REQUIRE(floats(va.take()[0]) == std::vector<double>{5, 6, 2});
    const NodeId b = hh.add("array.peaks @threshold 0.5 @distance 3");
    const Probe pb = hh.probe(b, 0);
    hh.send(b, 0, arr(x));
    REQUIRE(floats(pb.take()[0]) == std::vector<double>{1, 5});
}

TEST_CASE("tolist, from, waveform", "[array]")
{
    Harness hh = h();
    const NodeId fr = hh.add("array.from");
    const Probe fo = hh.probe(fr, 0);
    hh.send(fr, 0, Value::list({I(1), F(2.5)}));
    REQUIRE(fo.take() == std::vector<Value>{arr({1, 2.5})});
    const NodeId w = hh.add("waveform 0.25 @unit V");
    const Probe wo = hh.probe(w, 0);
    hh.engine.set_wall_base(Timestamp{5'000});
    hh.send(w, 0, arr({1, 2}));
    const Value wv = wo.take()[0];
    const Waveform &wf = as_wave(wv);
    REQUIRE(wf.dt == 0.25);
    REQUIRE(wf.unit == Symbol::intern("V"));
    REQUIRE(wf.t0 == Timestamp{5'000});
    hh.send(w, 1, F(0.5));
    hh.send(w, 0, arr({1}));
    const Value wv2 = wo.take()[0];
    REQUIRE(as_wave(wv2).dt == 0.5);
}

TEST_CASE("collect and ring", "[array]")
{
    Harness hh = h();
    const NodeId c = hh.add("collect 4 @hop 2");
    const Probe o = hh.probe(c, 0);
    for (int i = 0; i < 8; ++i) {
        hh.send(c, 0, I(i));
        hh.advance_ms(10);
    }
    const auto out = o.take();
    REQUIRE(out.size() == 3); // after 4, 6 and 8 samples
    REQUIRE(floats(out[0]) == std::vector<double>{0, 1, 2, 3});
    REQUIRE(floats(out[1]) == std::vector<double>{2, 3, 4, 5});
    REQUIRE(close(as_wave(out[2]).dt, 0.01));

    const NodeId r = hh.add("ring 3");
    const Probe ro = hh.probe(r, 0);
    for (int i = 0; i < 5; ++i)
        hh.send(r, 0, I(i));
    hh.bang(r);
    REQUIRE(floats(ro.take()[0]) == std::vector<double>{2, 3, 4});
    hh.send(r, 0, Value::symbol("clear"));
    hh.bang(r);
    REQUIRE(floats(ro.take()[0]).empty());
    hh.send(r, 0, Value::symbol("x"));
    REQUIRE(*hh.error(r) == "expected a number, bang or clear, got `x`");

    // collect: clear, errors, the wall-clock start of the first sample, the unit
    const NodeId c2 = hh.add("collect 2 @unit V");
    const Probe o2 = hh.probe(c2, 0);
    hh.engine.set_wall_base(Timestamp{1'000'000});
    hh.advance_ms(5);
    hh.send(c2, 0, I(1));
    hh.send(c2, 0, Value::symbol("clear"));
    const auto first_kept = static_cast<std::int64_t>(hh.engine.now().ns);
    hh.send(c2, 0, I(2));
    hh.advance_ms(20);
    hh.send(c2, 0, I(3));
    const Value w2 = o2.take()[0];
    const Waveform &w = as_wave(w2);
    REQUIRE(w.unit == Symbol::intern("V"));
    // wall base + the logical time of the first kept sample
    REQUIRE(w.t0.ns_since_epoch == 1'000'000 + first_kept);
    REQUIRE(close(w.dt, 0.02));
    hh.send(c2, 0, Value::symbol("x"));
    REQUIRE(*hh.error(c2) == "expected a number, got `x`");
}

// --- the binary codec -------------------------------------------------------------------------

TEST_CASE("pack.bin and unpack.bin", "[bin]")
{
    Harness hh = h();
    const NodeId p = hh.add("pack.bin <HHf");
    const NodeId u = hh.add("unpack.bin <HHf");
    const Probe po = hh.probe(p, 0), uo = hh.probe(u, 0);
    hh.send(p, 0, Value::list({I(1), I(500), F(21.5)}));
    const Value bytes = po.take()[0];
    REQUIRE(bytes.get_if<BytesPtr>() != nullptr);
    REQUIRE(**bytes.get_if<BytesPtr>() ==
            std::vector<std::uint8_t>{1, 0, 0xf4, 0x01, 0, 0, 0xac, 0x41});
    hh.send(u, 0, bytes);
    REQUIRE(uo.take() == std::vector<Value>{Value::list({I(1), I(500), F(21.5)})});
    // a list of byte values and a string are bytes too
    hh.send(u, 0, Value::list({I(1), I(0), I(0xf4), I(1), I(0), I(0), I(0xac), I(0x41)}));
    REQUIRE(uo.take() == std::vector<Value>{Value::list({I(1), I(500), F(21.5)})});

    const NodeId g = hh.add("pack.bin >h2xB?");
    const Probe go = hh.probe(g, 0);
    hh.send(g, 0, Value::list({I(-2), I(255), Value::from(true)}));
    REQUIRE(**go.take()[0].get_if<BytesPtr>() ==
            std::vector<std::uint8_t>{0xff, 0xfe, 0, 0, 0xff, 1});
    const NodeId gu = hh.add("unpack.bin !h2xB?");
    const Probe guo = hh.probe(gu, 0);
    hh.send(gu, 0, Value::bytes({0xff, 0xfe, 0, 0, 0xff, 1}));
    REQUIRE(guo.take() == std::vector<Value>{Value::list({I(-2), I(255), Value::from(true)})});
}

TEST_CASE("bin: all integer widths, byte orders and 64-bit values", "[bin]")
{
    Harness hh = h();
    const NodeId p = hh.add("pack.bin >bBhHiIqQdf");
    const NodeId u = hh.add("unpack.bin >bBhHiIqQdf");
    const Probe po = hh.probe(p, 0), uo = hh.probe(u, 0);
    const Value in = Value::list({I(-1), I(255), I(-300), I(65535), I(-70000), I(4294967295),
                                  I(INT64_MIN), I(-1), F(1.5), F(0.25)});
    hh.send(p, 0, in);
    const Value bytes = po.take()[0];
    REQUIRE((*bytes.get_if<BytesPtr>())->size() == 1 + 1 + 2 + 2 + 4 + 4 + 8 + 8 + 8 + 4);
    hh.send(u, 0, bytes);
    // `Q` of -1 round-trips as the same bit pattern: Int(-1) (as_i64 of the u64 cast)
    REQUIRE(uo.take() == std::vector<Value>{in});
}

TEST_CASE("bin: errors", "[bin]")
{
    Harness hh = h();
    const NodeId u = hh.add("unpack.bin <HHf");
    hh.send(u, 0, Value::list({I(1), I(2)}));
    REQUIRE(*hh.error(u) == "expected 8 bytes, got 2");
    hh.send(u, 0, F(1.5));
    REQUIRE(*hh.error(u) == "expected bytes, got float");
    hh.send(u, 0, Value::list({I(300), I(0), I(0), I(0), I(0), I(0), I(0), I(0)}));
    REQUIRE(*hh.error(u) == "expected bytes, got list");
    const NodeId p = hh.add("pack.bin B");
    hh.send(p, 0, I(300));
    REQUIRE(*hh.error(p) == "300 does not fit u8");
    hh.send(p, 0, Value::list({I(1), I(2)}));
    REQUIRE(*hh.error(p) == "format needs 1 values, got 2");
    hh.send(p, 0, Value::symbol("x"));
    REQUIRE(*hh.error(p) == "number expected, got `x`");
    hh.send(p, 0, I(-1));
    REQUIRE(*hh.error(p) == "-1 does not fit u8");
    REQUIRE(*hh.error(hh.add("pack.bin <z")) ==
            "cannot create `pack.bin <z`: unknown format code `z`");
    REQUIRE(*hh.error(hh.add("pack.bin")) ==
            "cannot create `pack.bin`: format expected, e.g. <HHf");
    REQUIRE(*hh.error(hh.add("pack.bin B3")) ==
            "cannot create `pack.bin B3`: count without a code at the end of the format");
    // a pad byte is written as 0 and skipped when reading
    const NodeId pad = hh.add("pack.bin x");
    const Probe po = hh.probe(pad, 0);
    hh.send(pad, 0, Value::list({}));
    REQUIRE(**po.take()[0].get_if<BytesPtr>() == std::vector<std::uint8_t>{0});
    // `?` is true for any truthy value
    const NodeId b = hh.add("pack.bin ?");
    const Probe bo = hh.probe(b, 0);
    hh.send(b, 0, I(0));
    hh.send(b, 0, I(7));
    REQUIRE(**bo.take()[0].get_if<BytesPtr>() == std::vector<std::uint8_t>{0});
}
