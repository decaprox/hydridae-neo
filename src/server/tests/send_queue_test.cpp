// The send queue: classes, merging, priorities, back pressure (04 §8).
#include "catch_amalgamated.hpp"
#include "hy/server/send_queue.hpp"

using namespace hy;
using namespace hy::server;
using namespace hy::protocol;

namespace {

Value big_array()
{
    return Value::array(Array::f64(std::vector<double>(100, 1.0)));
}
Value image()
{
    Image im;
    im.width = im.height = 1;
    im.stride = 1;
    im.data = std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{1});
    return Value::image(std::move(im));
}

ServerMsg decoded(const std::vector<std::uint8_t> &f)
{
    auto m = decode_server(f);
    REQUIRE(m.has_value());
    return *m;
}

} // namespace

TEST_CASE("values are classified by what they carry", "[server][queue]")
{
    REQUIRE(classify(Value::from(1.5)) == SendClass::Values);
    REQUIRE(classify(Value::string("x")) == SendClass::Values);
    REQUIRE(classify(Value::list({Value::from(1.0), Value::symbol("a")})) == SendClass::Values);
    REQUIRE(classify(big_array()) == SendClass::Data);
    REQUIRE(classify(Value::list({big_array(), big_array()})) == SendClass::Data); // a chart
    REQUIRE(classify(Value::dict({{Symbol::intern("rows"), big_array()}})) == SendClass::Data);
    REQUIRE(classify(image()) == SendClass::Video);
    REQUIRE(classify(Value::list({Value::from(1.0), image()})) == SendClass::Video);
}

TEST_CASE("control messages go first, in order, and are never merged", "[server][queue]")
{
    SendQueue q;
    q.push(Values{{{1, Value::from(1.0)}}});
    q.push(Log{std::nullopt, "a"});
    q.push(Log{std::nullopt, "b"});
    q.push(Reply{1, res::Ok{}});
    REQUIRE(q.pending(SendClass::Control) == 3);
    REQUIRE(std::get<Log>(decoded(*q.pop(true))).text == "a");
    REQUIRE(std::get<Log>(decoded(*q.pop(true))).text == "b");
    REQUIRE(std::holds_alternative<Reply>(decoded(*q.pop(true))));
    REQUIRE(std::holds_alternative<Values>(decoded(*q.pop(true))));
    REQUIRE_FALSE(q.pop(true).has_value());
    REQUIRE(q.empty());
}

TEST_CASE("only the latest value of a key is kept", "[server][queue]")
{
    SendQueue q;
    for (int i = 0; i < 100000; ++i) {
        q.push(Values{{{1, Value::from(static_cast<double>(i))}, {2, Value::from(0.0)}}});
        q.push(UiStates{{{NodeId{7}, Value::from(static_cast<double>(i))}}});
    }
    REQUIRE(q.pending(SendClass::Values) == 3); // two subs and one node, not 300000
    const auto v = std::get<Values>(decoded(*q.pop(false)));
    REQUIRE(v.items.size() == 2);
    REQUIRE(v.items[0].second == Value::from(99999.0));
    const auto u = std::get<UiStates>(decoded(*q.pop(false)));
    REQUIRE(u.items.size() == 1);
    REQUIRE(u.items[0].second == Value::from(99999.0));
    REQUIRE(q.empty());
}

TEST_CASE("data and video wait for an idle socket, video last", "[server][queue]")
{
    SendQueue q;
    q.push(
        UiStates{{{NodeId{1}, image()}, {NodeId{2}, big_array()}, {NodeId{3}, Value::from(1.0)}}});
    REQUIRE(q.pending(SendClass::Values) == 1);
    REQUIRE(q.pending(SendClass::Data) == 1);
    REQUIRE(q.pending(SendClass::Video) == 1);
    // a busy socket gets only the small values
    REQUIRE(std::get<UiStates>(decoded(*q.pop(false))).items[0].first == NodeId{3});
    REQUIRE_FALSE(q.pop(false).has_value());
    REQUIRE_FALSE(q.empty());
    // an idle one: data, then video
    REQUIRE(std::get<UiStates>(decoded(*q.pop(true))).items[0].first == NodeId{2});
    REQUIRE(std::get<UiStates>(decoded(*q.pop(true))).items[0].first == NodeId{1});
    REQUIRE(q.empty());
}

TEST_CASE("a client that does not read is cut off at the control limit", "[server][queue]")
{
    SendQueue q(1000);
    REQUIRE_FALSE(q.overflowed());
    for (int i = 0; i < 100; ++i)
        q.push(Log{std::nullopt, std::string(50, 'x')});
    REQUIRE(q.overflowed());
    while (q.pop(true)) {
    }
    REQUIRE_FALSE(q.overflowed());
    REQUIRE(q.control_bytes() == 0);
}

TEST_CASE("X-41: chart points waiting are joined, a reset replaces them", "[server][queue]")
{
    SendQueue q;
    const auto upd = [](bool reset, double keep_from, std::vector<double> x) {
        std::vector<double> y(x.size(), 1.0);
        return UiSeries{false, {SeriesUpdate{NodeId{3}, reset, keep_from, {{x, y}}}}};
    };
    q.push(upd(false, 0, {1, 2}));
    q.push(upd(false, 2, {3, 4})); // the older points scroll out while they wait
    REQUIRE(q.pending(SendClass::Data) == 1);
    REQUIRE_FALSE(q.pop(false).has_value()); // like data: only to an idle socket
    auto m = std::get<UiSeries>(decoded(*q.pop(true)));
    REQUIRE(m.items.size() == 1);
    REQUIRE_FALSE(m.items[0].reset);
    REQUIRE(m.items[0].series[0].x == std::vector<double>{2, 3, 4});
    REQUIRE(m.items[0].keep_from == 2);

    q.push(upd(false, 0, {5}));
    q.push(upd(true, 0, {1, 9}));
    q.push(upd(false, 0, {10})); // after a reset: still a reset, with the new point
    m = std::get<UiSeries>(decoded(*q.pop(true)));
    REQUIRE(m.items[0].reset);
    REQUIRE(m.items[0].series[0].x == std::vector<double>{1, 9, 10});
    REQUIRE(q.empty());
}

TEST_CASE("X-41: a slow client gets values and widgets in rounds", "[server][queue]")
{
    using namespace std::chrono_literals;
    SendQueue q;
    q.set_min_interval(100ms);
    const auto t0 = SendQueue::Clock::now();
    q.push(Values{{{1, Value::from(1.0)}}});
    q.push(UiStates{{{NodeId{2}, big_array()}}});
    REQUIRE(std::holds_alternative<Values>(decoded(*q.pop(true, t0))));
    REQUIRE(std::holds_alternative<UiStates>(decoded(*q.pop(true, t0)))); // the same round
    REQUIRE_FALSE(q.pop(true, t0).has_value());
    q.push(Values{{{1, Value::from(2.0)}}});
    q.push(Values{{{1, Value::from(3.0)}}});
    REQUIRE_FALSE(q.pop(true, t0 + 50ms).has_value()); // too early: merged meanwhile
    q.push(Log{std::nullopt, "control is never held"});
    REQUIRE(std::holds_alternative<Log>(decoded(*q.pop(true, t0 + 50ms))));
    REQUIRE(q.has_updates());
    const auto v = std::get<Values>(decoded(*q.pop(true, t0 + 100ms)));
    REQUIRE(v.items.size() == 1);
    REQUIRE(v.items[0].second == Value::from(3.0));
}
