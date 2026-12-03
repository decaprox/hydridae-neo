// Frames and the nine operations of Rust (port of the tests of
// rust:crates/hy-cv/src/{frame,ops}.rs), the camera on videotestsrc (port of tests/camera.rs; SKIP
// without gst-launch-1.0), video with view and probe (X-16), image.save.
#include <filesystem>
#include <unistd.h>

#include "catch_amalgamated.hpp"
#include "hy/cv/codec.hpp"
#include "hy/cv/frame.hpp"
#include "hy/cv/nodes.hpp"
#include "hy/cv/ops.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
using namespace hy::cv;
using namespace std::chrono_literals;

namespace {

Frame gradient()
{
    Frame f(8, 4, 1);
    for (std::size_t y = 0; y < 4; ++y)
        for (std::size_t x = 0; x < 8; ++x)
            f.data[y * 8 + x] = static_cast<std::uint8_t>(x * 32);
    return f;
}

Registry registry()
{
    Registry r = nodes_std::make_registry();
    register_nodes(r);
    return r;
}

Value image_of(Frame f)
{
    return std::move(f).into_value(Timestamp{7}, 3);
}

} // namespace

TEST_CASE("frame conversions", "[cv]")
{
    Image img;
    img.width = 2;
    img.height = 1;
    img.stride = 8; // padded rows
    img.format = PixelFormat::Rgb8;
    img.data = std::make_shared<const std::vector<std::uint8_t>>(
        std::vector<std::uint8_t>{255, 0, 0, 0, 0, 255, 9, 9});
    const Frame f = *Frame::from_image(img);
    REQUIRE(f.data == std::vector<std::uint8_t>{0, 0, 255, 255, 0, 0}); // red, blue in BGR
    REQUIRE(f.gray().data == std::vector<std::uint8_t>{76, 29});
    const Frame c = f.crop(Rect{1, 0, 5, 5});
    REQUIRE((c.w == 1 && c.h == 1));
    Frame big(4, 2, 1);
    big.data = {0, 100, 200, 255, 0, 100, 200, 255};
    REQUIRE(big.resize(2, 1).data.size() == 2);
    REQUIRE(big.to_rgb(2).w == 2);
    img.data = std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{1});
    REQUIRE(Frame::from_image(img).error() == "image data too short");
}

TEST_CASE("operations", "[cv]")
{
    const Frame f = gradient();
    const Frame t = threshold(f, 128.0, false);
    REQUIRE(std::vector(t.data.begin(), t.data.begin() + 8) ==
            std::vector<std::uint8_t>{0, 0, 0, 0, 255, 255, 255, 255});
    const auto [means, lo, hi, luma] = stats(f, Rect{4, 0, 4, 4});
    REQUIRE((lo == 128 && hi == 224));
    REQUIRE(std::abs(means[0] - 176.0) < 1e-9);
    REQUIRE(std::abs(luma - 176.0) < 1e-9);
    REQUIRE(edges(f).data[8 + 3] > 0); // a horizontal gradient gives edges
    REQUIRE(blur(f, 1).data[1] == 32); // (0 + 32 + 64) / 3
    const Frame d = draw(f, {Rect{0, 0, 3, 3}}, {0, 0, 255}, 1);
    REQUIRE(d.ch == 3);
    REQUIRE(std::vector(d.data.begin(), d.data.begin() + 3) ==
            std::vector<std::uint8_t>{0, 0, 255});
    REQUIRE(d.data[(1 * 8 + 1) * 3 + 2] == 32); // the inside is untouched (gray 32)
}

TEST_CASE("nodes process frames on their worker", "[cv]")
{
    Engine e(registry(), ClockMode::Real);
    const NodeId th = *e.add_node_text("cv.threshold 100");
    const NodeId st = *e.add_node_text("cv.stats");
    const NodeId df = *e.add_node_text("cv.diff");
    const auto bin = testing::probe(e, th, 0);
    const auto bright = testing::probe(e, st, 0);
    const auto motion = testing::probe(e, df, 1);
    for (NodeId n : {th, st, df})
        e.send(PortRef{n, 0}, image_of(gradient()));
    e.send(PortRef{df, 0}, image_of(Frame(8, 4, 1)));
    testing::wait_for(e, 3000ms, [&] { return bin.len() && bright.len() && motion.len() >= 2; });
    const ImagePtr out = *bin.values().front().get_if<ImagePtr>();
    REQUIRE((out->format == PixelFormat::Gray8 && out->timestamp.ns_since_epoch == 7 &&
             out->frame == 3));
    REQUIRE((*out->data)[3] == 0);
    REQUIRE((*out->data)[4] == 255);
    REQUIRE(bright.values().front() == Value::from(112.0));
    REQUIRE(motion.values()[0] == Value::from(0.0)); // the first frame: no previous one
    REQUIRE(motion.values()[1] == Value::from(112.0 / 255.0));

    e.send(PortRef{th, 0}, Value::from(1));
    REQUIRE(*e.node_error(th) ==
            "inlet 0 `image` expects image, got int"); // the engine checks the type
    e.send(PortRef{th, 1}, Value::symbol("x"));
    REQUIRE(*e.node_error(th) == "inlet 1 `level` expects number, got symbol");
    testing::Harness h(registry());
    REQUIRE(h.error(h.add("cv.resize wide"))->find("argument 1 must be a number") !=
            std::string::npos);
}

TEST_CASE("video: JPEG of the frame, ROI, view and probe (X-16)", "[cv][video]")
{
    Engine e(registry(), ClockMode::Real);
    const NodeId v = *e.add_node_text("video @width 16");
    const auto roi = testing::probe(e, v, 0);
    Frame f(32, 16, 3);
    for (std::size_t i = 0; i < f.w * f.h; ++i) {
        f.data[i * 3] = static_cast<std::uint8_t>(i % 32 * 8); // B grows to the right
        f.data[i * 3 + 2] = 200;
    }
    e.send(PortRef{v, 0}, image_of(f));
    std::optional<Value> state;
    testing::wait_for(e, 3000ms, [&] { return (state = e.ui_state(v)).has_value(); });
    REQUIRE(state);
    const auto &d = **state->get_if<DictPtr>();
    REQUIRE(d.at(Symbol::intern("w")) == Value::from(32));
    const auto jpeg = *d.at(Symbol::intern("jpeg")).get_if<BytesPtr>();
    const Frame dec = *decode_jpeg(*jpeg);
    REQUIRE((dec.w == 16 && dec.h == 8)); // scaled to @width
    REQUIRE(!d.contains(Symbol::intern("view")));

    // a ROI drawn by the user, clipped to the frame
    e.ui_input(v, Value::list({Value::from(30), Value::from(0), Value::from(10), Value::from(4)}));
    REQUIRE(roi.values().back() ==
            Value::list({Value::from(30), Value::from(0), Value::from(2), Value::from(4)}));

    // view: a region of 8 x 4 is encoded as is (narrower than @width)
    e.ui_input(
        v, Value::dict({{Symbol::intern("view"), Value::list({Value::from(4), Value::from(2),
                                                              Value::from(8), Value::from(4)})}}));
    testing::wait_for(e, 3000ms, [&] {
        state = e.ui_state(v);
        return state && (*state->get_if<DictPtr>())->contains(Symbol::intern("view"));
    });
    const auto &dv = **state->get_if<DictPtr>();
    REQUIRE(dv.at(Symbol::intern("view")) ==
            Value::list({Value::from(4), Value::from(2), Value::from(8), Value::from(4)}));
    const Frame vd = *decode_jpeg(**dv.at(Symbol::intern("jpeg")).get_if<BytesPtr>());
    REQUIRE((vd.w == 8 && vd.h == 4));

    // probe: the raw pixel, not the JPEG; nothing on outlet 0
    const auto before = roi.len();
    e.ui_input(
        v, Value::dict({{Symbol::intern("probe"), Value::list({Value::from(5), Value::from(1)})}}));
    const Value probed = *e.ui_state(v);
    const auto &dp = **probed.get_if<DictPtr>();
    REQUIRE(dp.at(Symbol::intern("probe")) ==
            Value::dict({{Symbol::intern("x"), Value::from(5)},
                         {Symbol::intern("y"), Value::from(1)},
                         {Symbol::intern("px"),
                          Value::list({Value::from(40), Value::from(0), Value::from(200)})}}));
    REQUIRE(roi.len() == before);
    e.ui_input(v, Value::dict(
                      {{Symbol::intern("probe"), Value::list({Value::from(99), Value::from(1)})}}));
    const Value outside = *e.ui_state(v);
    REQUIRE(!(*outside.get_if<DictPtr>())->contains(Symbol::intern("probe"))); // outside the frame
}

TEST_CASE("image.save writes JPEG and PNG", "[cv]")
{
    const auto dir =
        std::filesystem::temp_directory_path() / ("hy-cv-" + std::to_string(::getpid()));
    Engine e(registry(), ClockMode::Real);
    NodeDef jd("image.save");
    jd.args = {Value::string((dir / "a-{n}.jpg").string())};
    const NodeId j = e.add_node(jd);
    NodeDef pd("image.save");
    pd.args = {Value::string((dir / "sub" / "b.png").string())};
    const NodeId p = e.add_node(pd);
    const auto jp = testing::probe(e, j, 0);
    const auto pp = testing::probe(e, p, 0);
    e.send(PortRef{j, 0}, image_of(gradient()));
    e.send(PortRef{p, 0}, image_of(gradient()));
    testing::wait_for(e, 3000ms, [&] { return jp.len() && pp.len(); });
    REQUIRE(jp.values().front() == Value::string((dir / "a-000001.jpg").string()));
    REQUIRE(std::filesystem::file_size(dir / "a-000001.jpg") > 0);
    REQUIRE(std::filesystem::file_size(dir / "sub" / "b.png") > 0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("camera on videotestsrc", "[cv][camera]")
{
    HY_REQUIRE_PROGRAM(gst, "gst-launch-1.0");
    Engine e(registry(), ClockMode::Real);
    const NodeId c = *e.add_node_text("camera @width 64 @height 48 @fps 30");
    const auto frames = testing::probe(e, c, 0);
    testing::wait_for(e, 15000ms, [&] { return frames.len() >= 3; });
    if (frames.len() < 3 && e.node_error(c))
        HY_SKIP("gstreamer cannot run videotestsrc here: " + *e.node_error(c));
    REQUIRE(frames.len() >= 3);
    const ImagePtr f = *frames.values().front().get_if<ImagePtr>();
    REQUIRE((f->width == 64 && f->height == 48 && f->format == PixelFormat::Bgr8));
    REQUIRE(*e.node_status(c) == "64x48@30 test");
    e.send(PortRef{c, 0}, Value::symbol("stop"));
    REQUIRE(*e.node_status(c) == "stopped");
}

TEST_CASE("camera: the sources it offers (X-30)", "[cv]")
{
    Registry r;
    cv::register_nodes(r);
    const auto params = r.choices("camera");
    REQUIRE(params.size() == 2);
    REQUIRE(params[0].param == "@source");
    const auto &src = params[0].items;
    REQUIRE(src.size() >= 2);
    REQUIRE(src.front().value == "test");
    REQUIRE(src.back().value == "libcamera");
    for (std::size_t i = 1; i + 1 < src.size(); ++i) // whatever V4L2 capture devices there are
        REQUIRE(src[i].value.starts_with("/dev/video"));
    REQUIRE(params[1].param == "@pattern");
    REQUIRE(r.choices("cv.gray").empty());
    REQUIRE(r.choices("nonsense").empty());
}
