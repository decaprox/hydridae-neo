// Generators (`gen.*`), lists (`list.*`) and waveforms (`wave.*`) (owner, 2026-12-04).
#include <cmath>

#include "catch_amalgamated.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::nodes_std;
using hy::testing::Harness;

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
std::vector<double> nums(const std::vector<Value> &vs)
{
    std::vector<double> out;
    for (const Value &v : vs)
        out.push_back(v.as_f64().value_or(NAN));
    return out;
}
const std::vector<Value> &items(const Value &v)
{
    const auto *l = v.get_if<ListPtr>();
    REQUIRE(l != nullptr);
    return **l;
}

} // namespace

TEST_CASE("gen.sin runs on its clock: a sample every 1/rate s", "[gen]")
{
    Harness hh = h();
    const NodeId g = hh.add("gen.sin 1 @rate 4"); // a quarter of a period per sample
    auto o = hh.probe(g, 0);
    hh.bang(g);
    hh.advance_ms(1000); // 0, 0.25, 0.5, 0.75 s and the next period begins
    const auto v = nums(o.take());
    REQUIRE(v.size() >= 4);
    REQUIRE(std::fabs(v[0]) < 1e-9);
    REQUIRE(std::fabs(v[1] - 1) < 1e-9);
    REQUIRE(std::fabs(v[2]) < 1e-9);
    REQUIRE(std::fabs(v[3] + 1) < 1e-9);
    hh.send(g, 0, Value::symbol("stop"));
    hh.advance_ms(1000);
    REQUIRE(o.take().empty());
}

TEST_CASE("gen.tri, gen.square with its duty, gen.phase, amp and offset", "[gen]")
{
    Harness hh = h();
    const NodeId t = hh.add("gen.tri 1 @rate 4 @amp 2 @offset 1");
    const NodeId q = hh.add("gen.square 1 @rate 4 @duty 0.25");
    const NodeId p = hh.add("gen.phase 1 @rate 4");
    auto ot = hh.probe(t, 0), oq = hh.probe(q, 0), op = hh.probe(p, 0);
    for (const NodeId n : {t, q, p})
        hh.bang(n);
    hh.advance_ms(750);
    REQUIRE(nums(ot.take()) == std::vector<double>{1, 3, 1, -1});   // 1 + 2 * (0, 1, 0, -1)
    REQUIRE(nums(oq.take()) == std::vector<double>{1, -1, -1, -1}); // high for a quarter
    REQUIRE(nums(op.take()) == std::vector<double>{0, 0.25, 0.5, 0.75});
    hh.send(q, 2, F(0.75)); // the duty from the right
    hh.send(q, 0, Value::symbol("reset"));
    hh.advance_ms(1000);
    REQUIRE(nums(oq.take()) == std::vector<double>{1, 1, 1, -1});
}

TEST_CASE("a generator without a clock: a bang sends the value at that moment", "[gen]")
{
    Harness hh = h();
    const NodeId g = hh.add("gen.phase 2 @rate 0");
    auto o = hh.probe(g, 0);
    hh.bang(g);
    hh.advance_ms(100);
    hh.bang(g);
    hh.advance_ms(150);
    hh.bang(g);
    const auto v = nums(o.take());
    REQUIRE(v.size() == 3);
    REQUIRE(std::fabs(v[1] - 0.2) < 1e-9); // 2 Hz for 0.1 s
    REQUIRE(std::fabs(v[2] - 0.5) < 1e-9);
}

TEST_CASE("@block sends waveforms; gen.waveform plays a table", "[gen]")
{
    Harness hh = h();
    const NodeId g = hh.add("gen.sin 10 @rate 1000 @block 100");
    auto o = hh.probe(g, 0);
    hh.bang(g);
    hh.advance_ms(150);
    const auto blocks = o.take();
    REQUIRE(blocks.size() == 2); // at 0 and 100 ms
    const auto *w = blocks[0].get_if<WaveformPtr>();
    REQUIRE(w != nullptr);
    REQUIRE((*w)->samples.size() == 100);
    REQUIRE(std::fabs((*w)->dt - 0.001) < 1e-12);

    const NodeId t = hh.add("gen.waveform @rate 10");
    auto ot = hh.probe(t, 0);
    hh.send(t, 1, Value::list({I(1), I(2), I(3)}));
    hh.bang(t);
    hh.advance_ms(400);
    REQUIRE(nums(ot.take()) == std::vector<double>{1, 2, 3, 1, 2}); // round again
}

TEST_CASE("list objects", "[list]")
{
    Harness hh = h();
    const Value l = Value::list({I(3), Value::symbol("b"), I(1), Value::symbol("a")});
    const auto run = [&](const char *box, const Value &in, int inlet = 0, Value right = {}) {
        const NodeId n = hh.add(box);
        auto o = hh.probe(n, 0);
        if (inlet > 0)
            hh.send(n, inlet, std::move(right));
        hh.send(n, 0, in);
        auto got = o.take();
        REQUIRE(got.size() == 1);
        return got[0];
    };
    REQUIRE(run("list.len", l) == I(4));
    REQUIRE(run("list.get -1", l) == Value::symbol("a"));
    REQUIRE(items(run("list.slice 1 3", l)) == std::vector<Value>{Value::symbol("b"), I(1)});
    REQUIRE(items(run("list.append 9", l)).back() == I(9));
    REQUIRE(items(run("list.prepend 9", l)).front() == I(9));
    REQUIRE(items(run("list.concat", l, 1, Value::list({I(7)}))).size() == 5);
    REQUIRE(items(run("list.reverse", l)).front() == Value::symbol("a"));
    REQUIRE(items(run("list.sort", l)) ==
            std::vector<Value>{I(1), I(3), Value::symbol("a"), Value::symbol("b")});
    REQUIRE(run("list.find", l, 1, Value::symbol("a")) == I(3));
    REQUIRE(items(run("list.set 0 x", l)).front() == Value::symbol("x"));
    REQUIRE(items(run("list.range 3 10 5", Value::bang())) ==
            std::vector<Value>{I(10), I(15), I(20)});
    // a single value is a list of one
    REQUIRE(run("list.len", I(5)) == I(1));
}

TEST_CASE("waveform objects", "[wave]")
{
    Harness hh = h();
    const NodeId mk = hh.add("wave.dt 0.5"); // a list becomes a waveform at dt 0.5
    auto ow = hh.probe(mk, 0);
    hh.send(mk, 0, Value::list({I(1), I(2), I(3), I(4)}));
    const Value w = ow.take().at(0);
    REQUIRE(w.get_if<WaveformPtr>() != nullptr);
    const NodeId info = hh.add("wave.info");
    auto len = hh.probe(info, 0), dt = hh.probe(info, 1), dur = hh.probe(info, 2);
    hh.send(info, 0, w);
    REQUIRE(len.take() == std::vector<Value>{I(4)});
    REQUIRE(dt.take() == std::vector<Value>{F(0.5)});
    REQUIRE(dur.take() == std::vector<Value>{F(2.0)});
    const NodeId sl = hh.add("wave.slice 0.5 1.5"); // samples 1 and 2
    auto os = hh.probe(sl, 0);
    hh.send(sl, 0, w);
    const auto got_part = os.take();
    const auto *part = got_part.at(0).get_if<WaveformPtr>();
    REQUIRE(((*part)->samples.size() == 2 && *(*part)->samples.get_f64(0) == 2));
    const NodeId cat = hh.add("wave.concat");
    auto oc = hh.probe(cat, 0);
    hh.send(cat, 1, Value::list({I(5)}));
    hh.send(cat, 0, w);
    const auto got_cat = oc.take();
    REQUIRE((*got_cat.at(0).get_if<WaveformPtr>())->samples.size() == 5);
    const NodeId tm = hh.add("wave.times");
    auto ot = hh.probe(tm, 0);
    hh.send(tm, 0, w);
    const auto got_times = ot.take();
    REQUIRE(*got_times.at(0).get_if<Array>()->get_f64(3) == 1.5);
}

TEST_CASE("gen: a new frequency in the box does not stop it; @autostart turned on starts it",
          "[gen]")
{
    Harness hh = h();
    const NodeId g = hh.add("gen.phase 1 @rate 4");
    auto o = hh.probe(g, 0);
    hh.bang(g);
    hh.advance_ms(600); // 0, 0.25, 0.5 at 0, 250, 500 ms
    REQUIRE(nums(o.take()) == std::vector<double>{0, 0.25, 0.5});
    REQUIRE(hh.engine.set_args(g, {I(2)}).has_value());
    hh.advance_ms(500); // on from the same phase, now half a period a sample: 750, 1000 ms
    REQUIRE(nums(o.take()) == std::vector<double>{0.75, 0.25});
    hh.send(g, 0, Value::symbol("stop"));
    REQUIRE(hh.engine.set_args(g, {I(1)}).has_value()); // stopped stays stopped
    hh.advance_ms(500);
    REQUIRE(o.take().empty());

    const NodeId s = hh.add("gen.sin 1 @rate 4");
    auto os = hh.probe(s, 0);
    REQUIRE(hh.engine.set_attr(s, "autostart", Value::from(true)).has_value());
    hh.advance_ms(300);
    REQUIRE(nums(os.take()).size() == 2); // at once, and 250 ms later
}

TEST_CASE("gen.waveform keeps its table through a recreation", "[gen]")
{
    Harness hh = h();
    const NodeId g = hh.add("gen.waveform @rate 4");
    auto o = hh.probe(g, 0);
    hh.send(g, 1, Value::list({F(1), F(2), F(3)}));
    hh.bang(g);
    hh.advance_ms(300); // 1, 2
    REQUIRE(nums(o.take()) == std::vector<double>{1, 2});
    REQUIRE(hh.engine.set_args(g, {}).has_value());
    hh.advance_ms(500); // 3, then from the start
    REQUIRE(nums(o.take()) == std::vector<double>{3, 1});
}
