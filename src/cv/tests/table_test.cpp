// The cv.* nodes of the table (ADR-0013): every operation on a synthetic frame with a known answer.
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>

#include "catch_amalgamated.hpp"
#include "hy/cv/frame.hpp"
#include "hy/cv/nodes.hpp"
#include "hy/engine/testing.hpp"
#include "hy/nodes_std/nodes_std.hpp"

using namespace hy;
using namespace hy::cv;
using namespace std::chrono_literals;

namespace {

Registry registry()
{
    Registry r = nodes_std::make_registry();
    register_nodes(r);
    return r;
}

/// 40×30 black BGR frame with a white 10×8 rectangle at (5, 4) and a red one 6×6 at (25, 15).
Frame scene()
{
    Frame f(40, 30, 3);
    for (std::size_t y = 4; y < 12; ++y)
        for (std::size_t x = 5; x < 15; ++x)
            for (std::size_t c = 0; c < 3; ++c)
                f.data[(y * 40 + x) * 3 + c] = 255;
    for (std::size_t y = 15; y < 21; ++y)
        for (std::size_t x = 25; x < 31; ++x)
            f.data[(y * 40 + x) * 3 + 2] = 255;
    return f;
}

Value v(Frame f)
{
    return std::move(f).into_value(Timestamp{1}, 1);
}

Frame frame_of(const Value &x)
{
    return *Frame::from_image(**x.get_if<ImagePtr>());
}

/// Runs `box` on `in` (and `other` into inlet 1); the values of every outlet.
std::vector<std::vector<Value>> run(std::string_view box, Frame in,
                                    std::optional<Frame> other = std::nullopt, int frames = 1)
{
    Engine e(registry(), ClockMode::Real);
    auto id = e.add_node_text(box);
    REQUIRE(id.has_value());
    const NodeId n = *id;
    if (e.node_error(n))
        FAIL(*e.node_error(n));
    std::vector<testing::Probe> probes;
    for (std::size_t o = 0; o < e.ports(n)->outlets.size(); ++o)
        probes.push_back(testing::probe(e, n, static_cast<int>(o)));
    if (other)
        e.send(PortRef{n, 1}, v(*other));
    for (int i = 0; i < frames; ++i) {
        e.send(PortRef{n, 0}, v(in));
        testing::wait_for(e, 3000ms, [&] {
            return std::ranges::any_of(
                       probes,
                       [&](const auto &p) { return p.len() > static_cast<std::size_t>(i); }) ||
                   e.node_error(n);
        });
    }
    if (e.node_error(n))
        FAIL(*e.node_error(n));
    std::vector<std::vector<Value>> out;
    for (const auto &p : probes)
        out.push_back(p.values());
    return out;
}

std::uint8_t px(const Frame &f, std::size_t x, std::size_t y, std::size_t c = 0)
{
    return f.data[(y * f.w + x) * f.ch + c];
}

} // namespace

TEST_CASE("colour and geometry", "[cv][table]")
{
    const Frame g = frame_of(run("cv.convert gray", scene())[0][0]);
    REQUIRE((g.ch == 1 && px(g, 7, 6) == 255 && px(g, 27, 17) == 76));
    const Frame hsv = frame_of(run("cv.convert hsv", scene())[0][0]);
    REQUIRE((hsv.ch == 3 && px(hsv, 27, 17, 0) == 0 && px(hsv, 27, 17, 1) == 255));
    const Frame flipped = frame_of(run("cv.flip h", scene())[0][0]);
    REQUIRE((px(flipped, 39 - 7, 6) == 255 && px(flipped, 7, 6) == 0));
    const Frame rot = frame_of(run("cv.rotate 90", scene())[0][0]);
    REQUIRE((rot.w == 30 && rot.h == 40));
    const Frame mask =
        frame_of(run("cv.inrange 0 200 200 10 255 255", scene())[0][0]); // red in HSV
    REQUIRE((mask.ch == 1 && px(mask, 27, 17) == 255 && px(mask, 7, 6) == 0));
    const Frame red = frame_of(run("cv.channel 2", scene())[0][0]);
    REQUIRE((px(red, 27, 17) == 255 && px(red, 2, 2) == 0));
}

TEST_CASE("filters", "[cv][table]")
{
    const Frame gs = frame_of(run("cv.gaussian 5", scene())[0][0]);
    REQUIRE((px(gs, 10, 8) == 255 && px(gs, 5, 4) > 0 && px(gs, 5, 4) < 255)); // the edge softens
    Frame noisy = scene();
    noisy.data[(20 * 40 + 10) * 3] = 255; // a lone white dot (blue channel)
    REQUIRE(px(frame_of(run("cv.median 3", noisy)[0][0]), 10, 20) == 0);
    REQUIRE(px(frame_of(run("cv.bilateral 5", scene())[0][0]), 10, 8) == 255);
    const Frame sh = frame_of(run("cv.sharpen 1", scene())[0][0]);
    REQUIRE(px(sh, 10, 8) == 255);
    Frame dim(16, 16, 1);
    for (std::size_t i = 0; i < dim.data.size(); ++i)
        dim.data[i] = static_cast<std::uint8_t>(100 + i % 16);
    const Frame eq = frame_of(run("cv.equalize", dim)[0][0]);
    REQUIRE((*std::ranges::max_element(eq.data) == 255 && *std::ranges::min_element(eq.data) < 50));
    REQUIRE(frame_of(run("cv.clahe 2", dim)[0][0]).ch == 1);
}

TEST_CASE("morphology", "[cv][table]")
{
    const Frame er = frame_of(run("cv.erode 3", scene())[0][0]);
    REQUIRE((px(er, 5, 4) == 0 && px(er, 10, 8) == 255));
    const Frame di = frame_of(run("cv.dilate 3", scene())[0][0]);
    REQUIRE((px(di, 4, 3) == 255));
    Frame speck = scene();
    for (std::size_t c = 0; c < 3; ++c)
        speck.data[(25 * 40 + 2) * 3 + c] = 255; // a 1-pixel speck: opening removes it
    const Frame op = frame_of(run("cv.morph open 3", speck)[0][0]);
    REQUIRE((px(op, 2, 25) == 0 && px(op, 10, 8) == 255));
    Engine e(registry(), ClockMode::Real);
    REQUIRE(e.add_node_text("cv.morph twist").has_value());
    REQUIRE(e.node_error(NodeId{1})->find("unknown morphology `twist`") != std::string::npos);
}

TEST_CASE("thresholds and edges", "[cv][table]")
{
    const auto otsu = run("cv.otsu", scene());
    const Frame o = frame_of(otsu[0][0]);
    REQUIRE((px(o, 10, 8) == 255 && px(o, 1, 1) == 0));
    REQUIRE(*otsu[1][0].as_f64() >= 0.0);
    const Frame ad = frame_of(run("cv.adaptive 11 2", scene())[0][0]);
    REQUIRE(ad.ch == 1);
    const Frame ca = frame_of(run("cv.canny 50 150", scene())[0][0]);
    REQUIRE((px(ca, 5, 8) == 255 || px(ca, 4, 8) == 255));
    REQUIRE(px(ca, 10, 8) == 0);
    REQUIRE(px(frame_of(run("cv.sobel", scene())[0][0]), 5, 8) > 0);
    REQUIRE(px(frame_of(run("cv.laplacian", scene())[0][0]), 5, 8) > 0);
}

TEST_CASE("contours and features", "[cv][table]")
{
    const auto c = run("cv.contours @min_area 10", scene());
    REQUIRE(c[1][0] == Value::from(2));
    const auto &first = **(**c[0][0].get_if<ListPtr>())[0].get_if<DictPtr>();
    REQUIRE((first.at(Symbol::intern("x")) == Value::from(5) &&
             first.at(Symbol::intern("w")) == Value::from(10)));
    // a circle
    Frame circ(60, 60, 1);
    ::cv::Mat m(60, 60, CV_8UC1, circ.data.data());
    ::cv::circle(m, {30, 30}, 15, 255, 2);
    const auto circles = **run("cv.circles @min_r 10 @max_r 20", circ)[0][0].get_if<ListPtr>();
    REQUIRE(!circles.empty());
    const auto &cd = **circles[0].get_if<DictPtr>();
    REQUIRE(std::abs(*cd.at(Symbol::intern("x")).as_f64() - 30) < 3);
    Frame lf(80, 60, 1);
    ::cv::Mat lm(60, 80, CV_8UC1, lf.data.data());
    ::cv::line(lm, {10, 30}, {70, 30}, 255, 3);
    const auto lines = **run("cv.lines @threshold 20 @min_len 30", lf)[0][0].get_if<ListPtr>();
    REQUIRE(!lines.empty());
    const auto &l0 = **lines[0].get_if<ListPtr>();
    REQUIRE(std::abs(*l0[2].as_f64() - *l0[0].as_f64()) >= 30); // horizontal and long
    const auto corners = **run("cv.corners @dist 2", scene())[0][0].get_if<ListPtr>();
    REQUIRE(corners.size() >= 4);
    // the template: the red square, found where it is
    const Frame tpl = scene().crop(Rect{23, 13, 10, 10});
    const auto match = run("cv.match", scene(), tpl);
    const auto &md = **match[0][0].get_if<DictPtr>();
    REQUIRE((md.at(Symbol::intern("x")) == Value::from(23) &&
             md.at(Symbol::intern("y")) == Value::from(13)));
    REQUIRE(*md.at(Symbol::intern("score")).as_f64() > 0.99);
    // a QR code made by OpenCV itself
    auto enc = ::cv::QRCodeEncoder::create();
    ::cv::Mat qr;
    enc->encode("hydridae", qr);
    ::cv::resize(qr, qr, {qr.cols * 8, qr.rows * 8}, 0, 0, ::cv::INTER_NEAREST);
    ::cv::copyMakeBorder(qr, qr, 32, 32, 32, 32, ::cv::BORDER_CONSTANT, 255);
    Frame qf(static_cast<std::size_t>(qr.cols), static_cast<std::size_t>(qr.rows), 1);
    std::memcpy(qf.data.data(), qr.data, qf.data.size());
    REQUIRE(run("cv.qr", qf)[0] == std::vector{Value::string("hydridae")});
}

TEST_CASE("background and motion", "[cv][table]")
{
    const auto bg = run("cv.bgsub @history 5", scene(), std::nullopt, 3);
    REQUIRE(bg[1].size() == 3);
    REQUIRE(*bg[1].back().as_f64() < 0.05); // a still scene becomes background
    const auto flow = run("cv.flow", scene(), std::nullopt, 2);
    REQUIRE(flow[0].back() == Value::list({Value::from(0.0), Value::from(0.0)}));
}

TEST_CASE("drawing, statistics and pairs", "[cv][table]")
{
    const Frame t = frame_of(run("cv.text Hi @x 20 @y 28 @color green", scene())[0][0]);
    std::size_t green = 0;
    for (std::size_t i = 0; i < t.w * t.h; ++i)
        green += t.data[i * 3 + 1] == 220;
    REQUIRE(green > 0);
    const auto hist = **run("cv.histogram @bins 2", scene())[0][0].get_if<ListPtr>();
    REQUIRE(hist.size() == 3);
    REQUIRE(hist[0] ==
            Value::list({Value::from(1200 - 80), Value::from(80)})); // blue: the white box
    REQUIRE(*run("cv.coverage", scene())[0][0].as_f64() == Catch::Approx((80.0 + 36.0) / 1200.0));
    Frame mask(40, 30, 1);
    for (std::size_t x = 0; x < 20; ++x)
        for (std::size_t y = 0; y < 30; ++y)
            mask.data[y * 40 + x] = 255;
    const Frame masked = frame_of(run("cv.mask", scene(), mask)[0][0]);
    REQUIRE((px(masked, 10, 8) == 255 && px(masked, 27, 17, 2) == 0)); // the red box is cut away
    const Frame blend = frame_of(run("cv.blend 0.5", scene(), Frame(40, 30, 3))[0][0]);
    REQUIRE(std::abs(int{px(blend, 10, 8)} - 128) <= 1);
    const Frame ad = frame_of(run("cv.absdiff", scene(), scene())[0][0]);
    REQUIRE(*std::ranges::max_element(ad.data) == 0);

    Engine e(registry(), ClockMode::Real);
    const NodeId n = *e.add_node_text("cv.mask");
    e.send(PortRef{n, 0}, v(scene()));
    testing::wait_for(e, 2000ms, [&] { return e.node_error(n) != nullptr; });
    REQUIRE(*e.node_error(n) == "no mask (right inlet)");
}

TEST_CASE("every table node is registered with docs", "[cv][table]")
{
    Registry r = registry();
    std::size_t cv = 0;
    for (const NodeDoc *d : r.docs())
        if (d->category == "cv" && d->name.starts_with("cv."))
            ++cv;
    REQUIRE(cv == 42); // ADR-0013: the nine of Rust and the table
}
