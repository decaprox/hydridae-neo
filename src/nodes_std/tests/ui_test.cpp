// Port of rust:crates/hy-nodes-std/tests/ui.rs: UI nodes, engine-side state, client input,
// in-place attribute changes.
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
std::vector<double> floats(const Value &v)
{
    const auto *a = v.get_if<Array>();
    REQUIRE(a != nullptr);
    const auto *d = std::get_if<std::vector<double>>(&a->data());
    REQUIRE(d != nullptr);
    return *d;
}
const std::vector<Value> &list_of(const Value &v)
{
    const auto *l = v.get_if<ListPtr>();
    REQUIRE(l != nullptr);
    return **l;
}
using Updates = std::vector<std::pair<NodeId, Value>>;

} // namespace

TEST_CASE("slider clamps and reports state", "[ui]")
{
    Harness hh = h();
    const NodeId s = hh.add("slider @min 0 @max 10");
    auto out = hh.probe(s, 0);
    REQUIRE(*hh.engine.widget(s) == "slider");
    hh.engine.take_ui_updates();

    hh.engine.ui_input(s, F(20.0)); // from a client
    REQUIRE(out.take() == std::vector<Value>{F(10.0)});
    REQUIRE(hh.engine.take_ui_updates() == Updates{{s, F(10.0)}});

    hh.send(s, 1, F(3.0)); // cold: no output
    REQUIRE(out.take().empty());
    hh.bang(s);
    REQUIRE(out.take() == std::vector<Value>{F(3.0)});
}

TEST_CASE("an attribute change keeps the widget state", "[ui]")
{
    Harness hh = h();
    const NodeId s = hh.add("number @int");
    hh.send(s, 0, F(7.4));
    Graph g = hh.engine.patch().graph;
    NodeDef *def = g.node_mut(s);
    REQUIRE(def != nullptr);
    def->attrs["max"] = I(5);
    def->attrs["size"] = Value::list({I(80), I(30)});
    def->attrs["label"] = Value::symbol("volts");
    hh.engine.apply_graph(g);
    // not recreated: the value is kept (and clamped to the new max)
    REQUIRE(hh.engine.ui_state(s) == std::optional<Value>(I(5)));
}

TEST_CASE("a note takes @text and @tone in place and says so in its description", "[ui]")
{
    // M12-05: the tone of a note (text, weak, dim) is an attribute like @text; no ports, no state
    Harness hh = h();
    const NodeId n = hh.add("note");
    REQUIRE(hh.engine.ui_state(n) == std::nullopt);
    Graph g = hh.engine.patch().graph;
    NodeDef *def = g.node_mut(n);
    REQUIRE(def != nullptr);
    def->attrs["text"] = Value::string("# Title\nbody");
    def->attrs["tone"] = Value::symbol("dim");
    def->attrs["size"] = Value::list({I(300), I(31)});
    hh.engine.apply_graph(g);
    REQUIRE(hh.engine.patch().graph.node(n)->attrs.at("tone") == Value::symbol("dim"));
    const auto reg = make_registry();
    const NodeDoc *d = nullptr;
    for (const NodeDoc *doc : reg.docs())
        if (doc->name == "note")
            d = doc;
    REQUIRE(d != nullptr);
    REQUIRE(d->description.find("@tone text|weak|dim") != std::string::npos);
}

TEST_CASE("toggle, button, menu", "[ui]")
{
    Harness hh = h();
    const NodeId t = hh.add("toggle");
    auto o = hh.probe(t, 0);
    hh.bang(t);
    hh.bang(t);
    hh.engine.ui_input(t, Value::from(true));
    REQUIRE(o.take() ==
            std::vector<Value>{Value::from(true), Value::from(false), Value::from(true)});

    const NodeId b = hh.add("button");
    auto ob = hh.probe(b, 0);
    hh.engine.ui_input(b, Value::bang());
    REQUIRE(ob.take() == std::vector<Value>{Value::bang()});
    REQUIRE(hh.engine.ui_state(b) == std::optional<Value>(I(1)));

    const NodeId m = hh.add("menu off slow fast");
    auto idx = hh.probe_labeled(m, 0, "index");
    hh.probe_labeled(m, 1, "item");
    hh.journal();
    hh.send(m, 0, Value::symbol("fast"));
    REQUIRE(idx.take() == std::vector<Value>{I(2)});
    const auto j = hh.journal();
    REQUIRE(j.size() == 2);
    REQUIRE(j[0] == std::pair<std::string, Value>{"item", Value::symbol("fast")});
    REQUIRE(j[1] == std::pair<std::string, Value>{"index", I(2)});

    hh.send(m, 0, Value::symbol("nope"));
    REQUIRE(hh.error(m).value() == "no item `nope`");
}

TEST_CASE("valve passes messages only while it is open", "[ui]")
{
    Harness hh = h();
    const NodeId v = hh.add("valve");
    auto o = hh.probe(v, 0);
    hh.send(v, 0, I(1)); // closed: nothing
    REQUIRE(o.take().empty());
    REQUIRE(hh.engine.ui_state(v) == std::optional<Value>(Value::from(false)));
    hh.engine.ui_input(v, Value::from(true)); // a click opens it
    hh.send(v, 0, I(2));
    hh.send(v, 0, Value::symbol("go"));
    REQUIRE(o.take() == std::vector<Value>{I(2), Value::symbol("go")});
    hh.send(v, 1, Value::bang()); // the right inlet: bang flips (closed again)
    hh.send(v, 0, I(3));
    REQUIRE(o.take().empty());
    hh.send(v, 1, I(1)); // a number sets
    hh.send(v, 0, Value::bang());
    REQUIRE(o.take() == std::vector<Value>{Value::bang()});
    const NodeId open = hh.add("valve 1"); // open from the start
    auto oo = hh.probe(open, 0);
    hh.send(open, 0, I(5));
    REQUIRE(oo.take() == std::vector<Value>{I(5)});
}

TEST_CASE("a chart scrolls by default, keeps everything with @keep all", "[ui]")
{
    Harness hh = h();
    const NodeId scroll = hh.add("chart @span 1");
    const NodeId all = hh.add("chart @span 1 @keep all");
    const auto count = [&](NodeId c) {
        const auto d = hh.engine.export_data(c);
        const ListPtr &series = *d->get_if<ListPtr>();
        const ListPtr &tv = *(*series)[0].get_if<ListPtr>();
        return (*tv)[1].get_if<Array>()->size();
    };
    for (int i = 0; i < 50; ++i) {
        hh.send(scroll, 0, I(i));
        hh.send(all, 0, I(i));
        hh.engine.advance(std::chrono::milliseconds(100)); // five seconds in all
    }
    REQUIRE(count(scroll) < 20); // about the last 1.2 s
    REQUIRE(count(all) == 50);
}

TEST_CASE("a chart gives every point it keeps for a file, the screen gets fewer", "[ui]")
{
    Harness hh = h();
    const NodeId c = hh.add("chart @span 100000");
    for (int i = 0; i < 3000; ++i)
        hh.send(c, 0, I(i));
    const auto shown = hh.engine.ui_state(c);
    const auto all = hh.engine.export_data(c);
    REQUIRE(all.has_value());
    const auto points = [](const Value &v) {
        const ListPtr &series = *v.get_if<ListPtr>();
        const ListPtr &tv = *(*series)[0].get_if<ListPtr>();
        return (*tv)[1].get_if<Array>()->size();
    };
    REQUIRE((*all->get_if<ListPtr>())->size() == 1);
    REQUIRE(points(*all) == 3000);
    REQUIRE(points(*shown) < 3000);
}

TEST_CASE("a chart dumps the points it keeps as arrays on `dump`", "[ui]")
{
    Harness hh = h();
    const NodeId c = hh.add("chart @span 100000");
    auto out = hh.probe(c, 0);
    for (int i = 0; i < 2500; ++i) // more than the screen gets: all of them come out
        hh.send(c, 0, I(i));
    hh.send(c, 0, Value::symbol("dump"));
    auto got = out.take();
    REQUIRE(got.size() == 1);
    const ListPtr &tv = *got[0].get_if<ListPtr>();
    REQUIRE(tv->size() == 2);
    REQUIRE(floats((*tv)[1]).size() == 2500);
    REQUIRE(floats((*tv)[1]).back() == 2499);
    REQUIRE(floats((*tv)[0]).size() == 2500);
    hh.send(c, 0, Value::list({Value::symbol("dump"), Value::symbol("values")}));
    REQUIRE(floats(out.take().at(0)).front() == 0);
    hh.send(c, 0, Value::list({Value::symbol("dump"), Value::symbol("nope")}));
    REQUIRE(out.take().empty());
    REQUIRE(hh.error(c).has_value());

    const NodeId two = hh.add("chart 2");
    auto out2 = hh.probe(two, 0);
    hh.send(two, 0, F(1.5));
    hh.send(two, 1, F(-1));
    hh.send(two, 1, F(-2));
    hh.send(two, 1, Value::list({Value::symbol("dump"), Value::symbol("v")})); // any inlet
    const Value dumped = out2.take().at(0);
    const ListPtr &both = *dumped.get_if<ListPtr>();
    REQUIRE(both->size() == 2);
    REQUIRE(floats((*both)[0]) == std::vector<double>{1.5});
    REQUIRE(floats((*both)[1]) == std::vector<double>{-1, -2});
}

TEST_CASE("message box sends its arguments on a click or any input", "[ui]")
{
    Harness hh = h();
    const NodeId one = hh.add("message 42");
    auto o1 = hh.probe(one, 0);
    hh.engine.ui_input(one, Value::bang());
    hh.send(one, 0, Value::symbol("anything"));
    REQUIRE(o1.take() == std::vector<Value>{I(42), I(42)});
    REQUIRE(hh.engine.ui_state(one) == std::optional<Value>(I(2)));
    const NodeId many = hh.add("msg 1 2 3");
    auto o2 = hh.probe(many, 0);
    hh.engine.ui_input(many, Value::bang());
    const auto got = o2.take();
    REQUIRE(got.size() == 1);
    REQUIRE(list_of(got[0]) == std::vector<Value>{I(1), I(2), I(3)});
    const NodeId bang = hh.add("message bang");
    auto o3 = hh.probe(bang, 0);
    hh.engine.ui_input(bang, Value::bang());
    REQUIRE(o3.take() == std::vector<Value>{Value::bang()});
}

TEST_CASE("scope keeps the last samples of every channel", "[ui]")
{
    Harness hh = h();
    const NodeId sc = hh.add("scope 2 @samples 16");
    for (int i = 0; i < 100; ++i)
        hh.send(sc, 0, F(i));
    hh.send(sc, 1, Value::array(Array::f64({1, 2, 3})));
    const auto st = hh.engine.ui_state(sc);
    REQUIRE(st.has_value());
    const auto &ch = list_of(*st);
    REQUIRE(ch.size() == 2);
    const auto a = floats(ch[0]);
    REQUIRE(a.size() <= 32); // twice the samples: the client shows them after its trigger
    REQUIRE(a.back() == 99.0);
    REQUIRE(floats(ch[1]) == std::vector<double>{1, 2, 3});
    hh.send(sc, 0, Value::symbol("clear"));
    REQUIRE(floats(list_of(*hh.engine.ui_state(sc))[0]).empty());
}

TEST_CASE("chart keeps its span and series", "[ui]")
{
    Harness hh = h();
    const NodeId c = hh.add("chart 2 @span 1");
    for (int i = 0; i < 30; ++i) {
        hh.send(c, 0, F(i));
        hh.send(c, 1, F(-i));
        hh.advance_ms(100);
    }
    auto state = hh.engine.ui_state(c);
    REQUIRE(state.has_value());
    const auto &series = list_of(*state);
    REQUIRE(series.size() == 2);
    const auto &s0 = list_of(series[0]);
    const auto t = floats(s0[0]);
    const auto v = floats(s0[1]);
    INFO("kept " << t.size());
    REQUIRE(t.size() <= 13); // about span * 1.2 seconds of 10 Hz data
    REQUIRE(v.back() == 29.0);
    hh.send(c, 0, Value::symbol("clear"));
    state = hh.engine.ui_state(c);
    REQUIRE(floats(list_of(list_of(*state)[0])[0]).empty());
}

TEST_CASE("indicators, plot, histogram, xy", "[ui]")
{
    Harness hh = h();
    const NodeId g = hh.add("gauge @max 10");
    hh.send(g, 0, I(4));
    REQUIRE(hh.engine.ui_state(g) == std::optional<Value>(I(4)));
    hh.send(g, 0, Value::symbol("x"));
    REQUIRE(hh.error(g).has_value());

    const NodeId p = hh.add("plot");
    hh.send(p, 0, Value::list({F(1.0), F(3.0)}));
    const auto xy = *hh.engine.ui_state(p);
    REQUIRE(floats(list_of(xy)[0]) == std::vector<double>{0.0, 1.0});
    REQUIRE(floats(list_of(xy)[1]) == std::vector<double>{1.0, 3.0});

    const NodeId hist = hh.add("histogram @bins 2 @min 0 @max 10");
    for (const std::int64_t v : {1, 2, 8})
        hh.send(hist, 0, I(v));
    const auto st = *hh.engine.ui_state(hist);
    REQUIRE(floats(list_of(st)[2]) == std::vector<double>{2.0, 1.0});

    const NodeId xyn = hh.add("xy @points 2");
    for (std::int64_t i = 0; i < 3; ++i)
        hh.send(xyn, 0, Value::list({I(i), I(i * i)}));
    const auto st2 = *hh.engine.ui_state(xyn);
    REQUIRE(floats(list_of(st2)[0]) == std::vector<double>{1.0, 2.0});
}

TEST_CASE("logic summary of a capture", "[ui]")
{
    Harness hh = h();
    const NodeId l = hh.add("logic");
    // D0 toggles every sample, D1 is high
    std::vector<std::uint8_t> data;
    for (std::uint32_t i = 0; i < 4000; ++i)
        data.push_back(static_cast<std::uint8_t>((i % 2) | 0b10));
    Digital d;
    d.t0 = Timestamp{0};
    d.samplerate = 1e6;
    d.channels = {Symbol::intern("D0"), Symbol::intern("D1")};
    d.unit_size = 1;
    d.data = std::make_shared<const std::vector<std::uint8_t>>(std::move(data));
    d.annotations = std::make_shared<const std::vector<Annotation>>(std::vector<Annotation>{
        {1000, 2000, Symbol::intern("uart"), Symbol::intern("uart"), "41"}});
    hh.send(l, 0, Value::digital(std::move(d)));

    const auto st = *hh.engine.ui_state(l);
    const auto *dict = st.get_if<DictPtr>();
    REQUIRE(dict != nullptr);
    const auto &rows = list_of((**dict).at(Symbol::intern("rows")));
    const auto *d0 = std::get_if<std::vector<std::uint8_t>>(&rows[0].get_if<Array>()->data());
    const auto *d1 = std::get_if<std::vector<std::uint8_t>>(&rows[1].get_if<Array>()->data());
    REQUIRE(d0 != nullptr);
    REQUIRE(d1 != nullptr);
    REQUIRE(d0->size() == 1500);
    REQUIRE(std::ranges::all_of(*d0, [](std::uint8_t b) { return b == 2; })); // D0 toggles
    REQUIRE(std::ranges::all_of(*d1, [](std::uint8_t b) { return b == 1; })); // D1 is high
    REQUIRE((**dict).at(Symbol::intern("ann")) ==
            Value::list({Value::list({F(0.25), F(0.5), Value::string("41")})}));
    REQUIRE((**dict).at(Symbol::intern("n")) == I(4000));
}

TEST_CASE("decimation keeps the extremes", "[ui]")
{
    Harness hh = h();
    const NodeId c = hh.add("chart @span 100000");
    for (int i = 0; i < 10000; ++i) {
        hh.send(c, 0, F(i == 5000 ? 100.0 : 0.0));
        hh.advance_ms(1);
    }
    const auto st = *hh.engine.ui_state(c);
    const auto t = floats(list_of(list_of(st)[0])[0]);
    const auto v = floats(list_of(list_of(st)[0])[1]);
    REQUIRE(t.size() <= 1000);
    REQUIRE(std::ranges::find(v, 100.0) != v.end());
    REQUIRE(std::ranges::is_sorted(t));
}

TEST_CASE("textedit, textlog, display, led", "[ui]")
{
    Harness hh = h();
    const NodeId e = hh.add("textedit hello world");
    auto o = hh.probe(e, 0);
    REQUIRE(hh.engine.ui_state(e) == std::optional<Value>(Value::string("hello world")));
    hh.engine.ui_input(e, Value::string("x"));
    REQUIRE(o.take() == std::vector<Value>{Value::string("x")});
    hh.send(e, 0, I(5)); // sets silently
    REQUIRE(o.take().empty());
    hh.bang(e);
    REQUIRE(o.take() == std::vector<Value>{Value::string("5")});

    const NodeId log = hh.add("textlog @lines 2");
    for (const std::int64_t v : {1, 2, 3})
        hh.send(log, 0, I(v));
    REQUIRE(hh.engine.ui_state(log) ==
            std::optional<Value>(Value::list({Value::string("2"), Value::string("3")})));

    const NodeId led = hh.add("led");
    REQUIRE(hh.engine.ui_state(led) == std::optional<Value>(Value::from(false)));
    hh.send(led, 0, I(1));
    REQUIRE(hh.engine.ui_state(led) == std::optional<Value>(I(1)));
    const NodeId disp = hh.add("display");
    REQUIRE(hh.engine.ui_state(disp) == std::optional<Value>(Value::bang()));
}

TEST_CASE("X-41: a chart's frames are its new points, a thinned reset now and then", "[ui]")
{
    Harness hh = h();
    const NodeId c = hh.add("chart 2 @span 100000");
    const auto frame = [&]() -> std::optional<SeriesFrame> {
        for (auto &u : hh.engine.take_ui_frame(false, true))
            if (u.id == c) {
                REQUIRE_FALSE(u.state.has_value()); // no plain client: no whole state made
                return u.series;
            }
        return std::nullopt;
    };
    auto f = frame();
    REQUIRE(f.has_value());
    REQUIRE(f->reset); // the first frame
    REQUIRE(f->series.size() == 2);
    for (int i = 0; i < 5; ++i) {
        hh.send(c, 0, I(i));
        hh.engine.advance(std::chrono::milliseconds(10));
    }
    hh.send(c, 1, I(7));
    f = frame();
    REQUIRE_FALSE(f->reset);
    REQUIRE(f->series[0].y == std::vector<double>{0, 1, 2, 3, 4});
    REQUIRE(f->series[1].y == std::vector<double>{7});
    REQUIRE_FALSE(frame().has_value()); // nothing new: the chart is not marked
    // a clear and too many points at once are resets
    hh.send(c, 0, Value::symbol("clear"));
    REQUIRE(frame()->reset);
    for (int i = 0; i < 1500; ++i)
        hh.send(c, 0, I(i));
    f = frame();
    REQUIRE(f->reset);
    REQUIRE(f->series[0].x.size() <= 1000);
    // appended frames until a client would hold too many, then a reset
    int resets = 0;
    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 500; ++i)
            hh.send(c, 0, I(i));
        resets += frame()->reset ? 1 : 0;
    }
    REQUIRE(resets >= 1);
    REQUIRE(resets <= 2);
}
