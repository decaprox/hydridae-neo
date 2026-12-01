// Stream math (`scale`, `clip`, windows, `ema`, `pid`, `line`, `random`, `deriv`, `integ`) and the
// shared numeric helpers: a port of the relevant tests of rust:crates/hy-nodes-std/tests/math.rs.
#include <cmath>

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
std::vector<double> floats(const Value &v)
{
    std::vector<double> out;
    const auto s = samples(v);
    REQUIRE(s.has_value());
    return s->first;
}
Value wave(std::vector<double> v, double dt)
{
    return Value::waveform(Waveform{Timestamp{1000}, dt, std::nullopt, Array::f64(std::move(v))});
}
std::vector<Value> fl(std::initializer_list<double> v)
{
    std::vector<Value> out;
    for (const double x : v)
        out.push_back(F(x));
    return out;
}

} // namespace

// --- helpers ----------------------------------------------------------------------------------

TEST_CASE("signal: samples of arrays, waveforms and numeric lists", "[signal]")
{
    REQUIRE(floats(arr({1, 2})) == std::vector<double>{1, 2});
    REQUIRE(floats(Value::array(Array::i64({3, 4}))) == std::vector<double>{3, 4});
    REQUIRE(floats(Value::list({I(1), F(2.5), Value::from(true)})) ==
            std::vector<double>{1, 2.5, 1});
    const auto w = samples(wave({1, 2}, 0.5));
    REQUIRE(w->second.has_value());
    REQUIRE(w->second->dt == 0.5);
    REQUIRE(w->second->t0 == Timestamp{1000});
    REQUIRE_FALSE(samples(Value::list({})).has_value()); // an empty list is not data
    REQUIRE_FALSE(samples(Value::list({I(1), Value::symbol("x")})).has_value());
    REQUIRE_FALSE(samples(Value::symbol("x")).has_value());
    REQUIRE_FALSE(samples(I(1)).has_value()); // a scalar is Data::Scalar, not samples
}

TEST_CASE("signal: map_numeric keeps the time base", "[signal]")
{
    REQUIRE(*map_numeric(I(2), [](double x) { return x * 3; }) == F(6));
    REQUIRE(floats(*map_numeric(arr({1, 2}), [](double x) { return x + 1; })) ==
            std::vector<double>{2, 3});
    const Value v = *map_numeric(wave({1, 2}, 0.25), [](double x) { return -x; });
    REQUIRE(v.get_if<WaveformPtr>() != nullptr);
    REQUIRE((*v.get_if<WaveformPtr>())->dt == 0.25);
    REQUIRE_FALSE(map_numeric(Value::symbol("a"), [](double x) { return x; }).has_value());
}

TEST_CASE("signal: broadcast", "[signal]")
{
    const std::vector<Data> ops{Data::of_scalar(10), Data::of_samples({1, 2, 3})};
    const auto r = broadcast(ops, [](std::span<const double> a) {
        return std::vector<double>{a[0] + a[1], a[0] * a[1]};
    });
    REQUIRE(r.has_value());
    REQUIRE(r->size() == 2);
    REQUIRE((*r)[0].samples == std::vector<double>{11, 12, 13});
    REQUIRE((*r)[1].samples == std::vector<double>{10, 20, 30});
    // scalars only: scalar outputs
    const auto s =
        broadcast(std::vector<Data>{Data::of_scalar(2), Data::of_scalar(3)},
                  [](std::span<const double> a) { return std::vector<double>{a[0] - a[1]}; });
    REQUIRE((*s)[0].is_scalar());
    REQUIRE(*(*s)[0].scalar == -1);
    // length mismatch
    const auto bad = broadcast(std::vector<Data>{Data::of_samples({1}), Data::of_samples({1, 2})},
                               [](std::span<const double> a) { return std::vector<double>{a[0]}; });
    REQUIRE(bad.error() == "array lengths differ: 1 and 2");
    // zero length: the number of outputs is still known
    const auto z =
        broadcast(std::vector<Data>{Data::of_samples({})},
                  [](std::span<const double> a) { return std::vector<double>{a[0], a[0]}; });
    REQUIRE(z->size() == 2);
    REQUIRE((*z)[0].samples.empty());
    // the first waveform's time base wins
    const Meta m{Timestamp{5}, 0.1, std::nullopt};
    const auto w =
        broadcast(std::vector<Data>{Data::of_samples({1}), Data::of_samples({2}, m)},
                  [](std::span<const double> a) { return std::vector<double>{a[0] + a[1]}; });
    REQUIRE((*w)[0].meta == m);
    REQUIRE(Data::from_value(I(3))->is_scalar());
    REQUIRE(Data::from_value(arr({1}))->into_value() == arr({1}));
}

// --- nodes ------------------------------------------------------------------------------------

TEST_CASE("scale, clip and windows", "[dsp]")
{
    Harness hh = h();
    const NodeId s = hh.add("scale 0 1023 0 5");
    const Probe o = hh.probe(s, 0);
    hh.send(s, 0, I(1023));
    hh.send(s, 0, arr({0.0, 511.5}));
    const auto v = o.take();
    REQUIRE(v[0] == F(5.0));
    REQUIRE(floats(v[1]) == std::vector<double>{0.0, 2.5});
    const NodeId c = hh.add("scale 0 10 0 100 @clip");
    const Probe oc = hh.probe(c, 0);
    hh.send(c, 0, I(20));
    REQUIRE(oc.take() == fl({100.0}));
    const NodeId cl = hh.add("clip -1 1");
    const Probe ocl = hh.probe(cl, 0);
    hh.send(cl, 0, F(-3.0));
    REQUIRE(ocl.take() == fl({-1.0}));

    const NodeId m = hh.add("mean 3"), med = hh.add("median 3"), mm = hh.add("minmax 3");
    const Probe om = hh.probe(m, 0), omed = hh.probe(med, 0), olo = hh.probe(mm, 0),
                ohi = hh.probe(mm, 1);
    for (const double x : {1.0, 2.0, 100.0, 4.0})
        for (const NodeId n : {m, med, mm})
            hh.send(n, 0, F(x));
    REQUIRE(om.take().back() == F(106.0 / 3.0));
    REQUIRE(omed.take() == fl({1.0, 1.5, 2.0, 4.0}));
    REQUIRE(olo.take().back() == F(2.0));
    REQUIRE(ohi.take().back() == F(100.0));
}

TEST_CASE("scale: parameters, errors, degenerate range, waveforms", "[dsp]")
{
    Harness hh = h();
    const NodeId s = hh.add("scale 1 1 0 10"); // in-lo == in-hi: t = 0
    const Probe o = hh.probe(s, 0);
    hh.send(s, 0, F(7));
    REQUIRE(o.take() == fl({0.0}));
    hh.send(s, 3, I(5)); // out-lo
    hh.send(s, 0, F(7));
    REQUIRE(o.take() == fl({5.0}));
    hh.send(s, 0, Value::symbol("x"));
    REQUIRE(*hh.error(s) == "expected a number or array, got symbol");
    hh.send(s, 0, I(1)); // a good input clears the error
    REQUIRE_FALSE(hh.error(s).has_value());
    // the time base of a waveform survives
    o.take();
    hh.send(s, 0, wave({1, 2}, 0.5));
    const Value out = o.take()[0];
    REQUIRE(out.get_if<WaveformPtr>() != nullptr);
    REQUIRE((*out.get_if<WaveformPtr>())->dt == 0.5);
    REQUIRE(*hh.error(hh.add("scale a")) ==
            "cannot create `scale a`: argument 1 must be a number, got `a`");
}

TEST_CASE("windows: resize, clear, errors, statistics", "[dsp]")
{
    Harness hh = h();
    const NodeId m = hh.add("mean 4");
    const Probe o = hh.probe(m, 0);
    for (const int x : {2, 4, 6, 8})
        hh.send(m, 0, I(x));
    REQUIRE(o.take() == fl({2, 3, 4, 5}));
    hh.send(m, 1, I(2)); // shrink: only 6 and 8 stay
    hh.send(m, 0, I(10));
    REQUIRE(o.take() == fl({9}));
    hh.send(m, 0, Value::symbol("clear"));
    hh.send(m, 0, I(1));
    REQUIRE(o.take() == fl({1}));
    hh.send(m, 0, Value::symbol("x"));
    REQUIRE(*hh.error(m) == "expected a number, got `x`");

    const NodeId r = hh.add("rms 3"), sd = hh.add("std 3");
    const Probe orms = hh.probe(r, 0), osd = hh.probe(sd, 0);
    for (const double x : {3.0, 4.0})
        for (const NodeId n : {r, sd})
            hh.send(n, 0, F(x));
    REQUIRE(orms.take().back() == F(std::sqrt((9.0 + 16.0) / 2.0)));
    REQUIRE(osd.take().back() == F(0.5)); // the population std of 3 4
    // N is at least 1
    const NodeId one = hh.add("mean 0");
    const Probe oo = hh.probe(one, 0);
    hh.send(one, 0, I(5));
    hh.send(one, 0, I(7));
    REQUIRE(oo.take() == fl({5, 7}));
}

TEST_CASE("ema and calculus", "[dsp]")
{
    Harness hh = h();
    const NodeId e = hh.add("ema 0.5");
    const Probe o = hh.probe(e, 0);
    for (const double x : {0.0, 10.0, 10.0})
        hh.send(e, 0, F(x));
    REQUIRE(o.take() == fl({0.0, 5.0, 7.5}));
    hh.send(e, 0, Value::symbol("reset"));
    hh.send(e, 0, F(4));
    REQUIRE(o.take() == fl({4.0})); // the first value after a reset is taken as is
    hh.send(e, 1, F(5));            // alpha is clamped to 1
    hh.send(e, 0, F(8));
    REQUIRE(o.take() == fl({8.0}));

    const NodeId d = hh.add("deriv"), i = hh.add("integ");
    const Probe od = hh.probe(d, 0), oi = hh.probe(i, 0);
    for (const double x : {0.0, 1.0, 2.0}) {
        hh.send(d, 0, F(x));
        hh.send(i, 0, F(2.0));
        hh.advance_ms(500);
    }
    REQUIRE(od.take() == fl({0.0, 2.0, 2.0}));
    REQUIRE(oi.take() == fl({0.0, 1.0, 2.0}));
    hh.send(i, 0, Value::symbol("reset"));
    hh.send(i, 0, F(2.0));
    REQUIRE(oi.take() == fl({0.0}));
    hh.send(d, 0, Value::symbol("x"));
    REQUIRE(*hh.error(d) == "expected a number, got `x`");
}

TEST_CASE("pid reaches the setpoint", "[dsp]")
{
    // a simple first-order plant: x += (u - x) * 0.1 per 100 ms step
    Harness hh = h();
    const NodeId p = hh.add("pid 2 1 0 @min -10 @max 10");
    const Probe o = hh.probe(p, 0);
    hh.send(p, 1, F(5.0));
    double x = 0.0;
    for (int i = 0; i < 300; ++i) {
        hh.send(p, 0, F(x));
        const double u = *o.take().back().as_f64();
        REQUIRE(u >= -10.0);
        REQUIRE(u <= 10.0);
        x += (u - x) * 0.1;
        hh.advance_ms(100);
    }
    INFO("x = " << x);
    REQUIRE(std::fabs(x - 5.0) < 0.05);
}

TEST_CASE("pid: first sample, saturation, reset, attributes", "[dsp]")
{
    Harness hh = h();
    const NodeId p = hh.add("pid 2 0 0");
    const Probe o = hh.probe(p, 0);
    hh.send(p, 1, F(1.0));
    hh.send(p, 0, F(0.0)); // error 1 -> 2
    REQUIRE(o.take() == fl({2.0}));
    REQUIRE(hh.engine.set_attr(p, "max", F(1.0)).has_value()); // in place
    hh.send(p, 0, F(0.0));
    REQUIRE(o.take() == fl({1.0}));
    hh.send(p, 0, Value::symbol("reset"));
    hh.send(p, 0, Value::symbol("oops"));
    REQUIRE(*hh.error(p) == "expected a number or reset, got `oops`");
    REQUIRE(hh.engine.set_attr(p, "label", Value::symbol("x")).has_value());
}

TEST_CASE("line ramps in logical time", "[dsp]")
{
    Harness hh = h();
    const NodeId l = hh.add("line 0 100");
    const Probe o = hh.probe(l, 0);
    hh.send(l, 0, Value::list({F(10.0), F(400.0)}));
    hh.advance_ms(500);
    REQUIRE(o.take() == fl({0.0, 2.5, 5.0, 7.5, 10.0}));
    hh.send(l, 0, F(-1.0)); // jump
    REQUIRE(o.take() == fl({-1.0}));
    // stop halts a ramp; the grain can be changed
    hh.send(l, 0, Value::list({F(0.0), F(1000.0)}));
    hh.advance_ms(250);
    o.take();
    hh.send(l, 0, Value::symbol("stop"));
    hh.advance_ms(500);
    REQUIRE(o.take().empty());
    hh.send(l, 1, F(0.0)); // grain below 1 ms is raised to 1 ms
    hh.send(l, 0, Value::list({F(1.0), F(3.0)}));
    hh.advance_ms(5);
    REQUIRE(o.take().size() == 4); // 0, 1, 2, 3 ms
    // a list that is not `target ms` is treated like any other value: it is not a number
    hh.send(l, 0, Value::list({F(1.0), F(2.0), F(3.0)}));
    REQUIRE(*hh.error(l) == "expected `target time-ms` or a number, got `1.0 2.0 3.0`");
}

TEST_CASE("random is repeatable with a seed", "[dsp]")
{
    Harness hh = h();
    const NodeId r = hh.add("random 10 20");
    const Probe o = hh.probe(r, 0);
    const auto run = [&] {
        hh.send(r, 0, Value::list({Value::symbol("seed"), I(42)}));
        for (int i = 0; i < 5; ++i)
            hh.bang(r);
    };
    run();
    const auto a = o.take();
    run();
    REQUIRE(a == o.take());
    for (const Value &v : a) {
        REQUIRE(*v.as_f64() >= 10.0);
        REQUIRE(*v.as_f64() < 20.0);
    }
    // the generator is xorshift64*: the first values for seed 1 are fixed forever
    const NodeId q = hh.add("random");
    const Probe oq = hh.probe(q, 0);
    hh.send(q, 0, Value::list({Value::symbol("seed"), I(1)}));
    hh.bang(q);
    hh.bang(q);
    const auto first = oq.take();
    std::uint64_t x = 1;
    std::vector<double> expect;
    for (int k = 0; k < 2; ++k) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        expect.push_back(static_cast<double>((x * 0x2545F4914F6CDD1DULL) >> 11) /
                         9007199254740992.0);
    }
    REQUIRE(*first[0].as_f64() == expect[0]);
    REQUIRE(*first[1].as_f64() == expect[1]);
    // negative and zero seeds are mapped to a positive state
    hh.send(q, 0, Value::list({Value::symbol("seed"), I(-1)}));
    hh.bang(q);
    hh.send(q, 0, Value::list({Value::symbol("seed"), I(1)}));
    hh.bang(q);
    const auto neg = oq.take();
    REQUIRE(neg[0] == neg[1]);
    // @int and the cold bounds
    const NodeId n = hh.add("random 5 8 @int");
    const Probe on = hh.probe(n, 0);
    hh.send(n, 0, Value::list({Value::symbol("seed"), I(7)}));
    for (int i = 0; i < 50; ++i)
        hh.bang(n);
    for (const Value &v : on.take()) {
        REQUIRE(v.get_if<std::int64_t>() != nullptr);
        REQUIRE(*v.as_i64() >= 5);
        REQUIRE(*v.as_i64() < 8);
    }
    hh.send(n, 1, I(100));
    hh.send(n, 2, I(101));
    hh.bang(n);
    REQUIRE(*on.take()[0].as_i64() == 100);
}
