// hy::Value <-> HyValue (ADR-0014): every kind both ways, borrowing without copies, bad values.
#include <cstddef>
#include <type_traits>

#include "catch_amalgamated.hpp"
#include "hy/plugin/values.hpp"

using namespace hy;
using namespace hy::plugin;

namespace {

Value round_trip(const Value &v)
{
    ValueView view(v);
    auto back = from_hy(*view.get());
    REQUIRE(back.has_value());
    return *back;
}

BytesPtr bytes(std::initializer_list<std::uint8_t> b)
{
    return std::make_shared<const std::vector<std::uint8_t>>(b);
}

} // namespace

// The C layout the ABI promises on the 64-bit Linux targets (x86_64, aarch64).
static_assert(sizeof(HyStr) == 16);
static_assert(sizeof(HyValue) == 40); // the largest member: an error, two HyStr
static_assert(offsetof(HyValue, u) == 8);
static_assert(sizeof(HyHost) == 8 * 9);
static_assert(sizeof(HyNodeType) == 16 * 4 + 8 * 8);
static_assert(std::is_standard_layout_v<HyValue> && std::is_trivially_copyable_v<HyValue>);

TEST_CASE("every kind of value crosses the boundary and comes back equal", "[values]")
{
    const Waveform w{.t0 = Timestamp{123},
                     .dt = 0.001,
                     .unit = Symbol::intern("V"),
                     .samples = Array::f32({1.0f, 2.5f})};
    const Waveform bare{.t0 = {}, .dt = 0, .unit = {}, .samples = Array::i64({1, 2, 3})};
    Digital d;
    d.t0 = Timestamp{5};
    d.samplerate = 1e6;
    d.channels = {Symbol::intern("D0"), Symbol::intern("D1")};
    d.unit_size = 1;
    d.data = bytes({0, 1, 2, 3});
    Image img;
    img.width = 2;
    img.height = 1;
    img.stride = 6;
    img.format = PixelFormat::Rgb8;
    img.timestamp = Timestamp{77};
    img.frame = 9;
    img.data = bytes({1, 2, 3, 4, 5, 6});

    const std::vector<Value> values = {
        Value::bang(),
        Value::from(true),
        Value::from(std::int64_t{-7}),
        Value::from(2.5),
        Value::quantity(3.0, Symbol::intern("mV")),
        Value::symbol("sym"),
        Value::string("text with ünicode"),
        Value::string(""),
        Value::list({}),
        Value::list({Value::from(1), Value::list({Value::symbol("a"), Value::string("b")})}),
        Value::dict({{Symbol::intern("x"), Value::from(1)},
                     {Symbol::intern("y"), Value::dict({{Symbol::intern("z"), Value::bang()}})}}),
        Value::array(Array::f64({1.0, 2.0})),
        Value::array(Array::f32({0.5f})),
        Value::array(Array::i64({-1, 0, 1})),
        Value::array(Array::u8({255, 0})),
        Value::array(Array::boolean({1, 0, 1})),
        Value::array(Array::f64({})),
        Value::waveform(w),
        Value::waveform(bare),
        Value::digital(d),
        Value::image(img),
        Value::bytes({0, 255, 10}),
        Value::timestamp(Timestamp{1'700'000'000'000'000'000}),
        Value::error("broken", Symbol::intern("src")),
        Value::error("no source"),
    };
    for (const Value &v : values) {
        INFO(v.type_name());
        REQUIRE(round_trip(v) == v);
    }
}

TEST_CASE("kinds match the Value variant numbers", "[values]")
{
    REQUIRE(ValueView(Value::bang()).get()->kind == HY_BANG);
    REQUIRE(ValueView(Value::string("s")).get()->kind == HY_STRING);
    REQUIRE(ValueView(Value::array(Array::u8({1}))).get()->kind == HY_ARRAY);
    REQUIRE(ValueView(Value::error("e")).get()->kind == HY_ERROR);
    REQUIRE(ValueView(Value::array(Array::boolean({1}))).get()->u.array.kind == HY_ARRAY_BOOL);
}

TEST_CASE("arrays, frames and bytes are lent without a copy", "[values]")
{
    const Value a = Value::array(Array::f64({1.0, 2.0, 3.0}));
    const auto &vec = std::get<std::vector<double>>(a.get_if<Array>()->data());
    ValueView va(a);
    REQUIRE(va.get()->u.array.data == vec.data());
    REQUIRE(va.get()->u.array.len == 3);

    Image img;
    img.width = 1;
    img.height = 1;
    img.stride = 1;
    img.data = bytes({42});
    const Value i = Value::image(img);
    ValueView vi(i);
    REQUIRE(vi.get()->u.image->data == (*i.get_if<ImagePtr>())->data->data());

    const Value s = Value::string("abc");
    ValueView vs(s);
    REQUIRE(reinterpret_cast<const char *>(vs.get()->u.str.ptr) ==
            (*s.get_if<StringPtr>())->data());
}

TEST_CASE("a malformed value from a plugin is an error, not a crash", "[values]")
{
    HyValue v{};
    v.kind = 99;
    REQUIRE(from_hy(v).error() == "plugin sent a value of unknown kind 99");

    v.kind = HY_ARRAY;
    v.u.array = HyArray{7, nullptr, 0};
    REQUIRE(from_hy(v).error() == "plugin sent an array of unknown kind 7");
    v.u.array = HyArray{HY_ARRAY_F64, nullptr, 3};
    REQUIRE(!from_hy(v).has_value());

    v.kind = HY_LIST;
    v.u.list = HyList{nullptr, 2};
    REQUIRE(!from_hy(v).has_value());

    v.kind = HY_WAVEFORM;
    v.u.waveform = nullptr;
    REQUIRE(!from_hy(v).has_value());

    HyImage img{};
    img.format = 42;
    v.kind = HY_IMAGE;
    v.u.image = &img;
    REQUIRE(from_hy(v).error() == "plugin sent an image of unknown pixel format 42");

    // an error deep inside a list surfaces
    HyValue bad{};
    bad.kind = 1000;
    HyValue list{};
    list.kind = HY_LIST;
    list.u.list = HyList{&bad, 1};
    REQUIRE(from_hy(list).error() == "plugin sent a value of unknown kind 1000");
}

TEST_CASE("bool arrays are normalised to 0 and 1", "[values]")
{
    const std::uint8_t raw[] = {0, 7, 1};
    HyValue v{};
    v.kind = HY_ARRAY;
    v.u.array = HyArray{HY_ARRAY_BOOL, raw, 3};
    REQUIRE(*from_hy(v) == Value::array(Array::boolean({0, 1, 1})));
}
