// M6-01: the client side of the `video` widget (06 §7, X-16) against a twin node that holds a fixed
// 64×48 frame: zoom anchored under the pointer, pan, the throttling of `view` and `probe`, the
// inspector label from the twin's answer, the ROI gesture.
#include <filesystem>
#include <mutex>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/canvas.hpp"
#include "hy/hub/hub.hpp"
#include "hy/nodes_std/nodes_std.hpp"
#include "loopback.hpp"

using namespace hy;
using namespace hy::editor;
using namespace hy::client::testing;

namespace {

constexpr std::int64_t FW = 64, FH = 48;

/// What the twin got from the client.
struct Seen
{
    std::vector<Value> views, probes, rois;
};
Seen seen;

const Value *field(const Value &v, const char *k)
{
    const DictPtr *d = v.get_if<DictPtr>();
    if (!d || !*d)
        return nullptr;
    const auto it = (*d)->find(Symbol::intern(k));
    return it == (*d)->end() ? nullptr : &it->second;
}

/// The twin of `video`: pixel (x, y) is B = x, G = y, R = x + y.
class Twin final : public Node
{
public:
    void on_ui(Ctx &ctx, Value v) override
    {
        if (const Value *view = field(v, "view")) {
            seen.views.push_back(*view);
            view_ = *view;
            ctx.ui_changed();
        } else if (const Value *at = field(v, "probe")) {
            seen.probes.push_back(*at);
            const ListPtr *l = at->get_if<ListPtr>();
            const auto x = (**l)[0].as_f64().value_or(-1), y = (**l)[1].as_f64().value_or(-1);
            const auto i = [](double n) { return Value::from(static_cast<std::int64_t>(n)); };
            if (x >= 0 && y >= 0 && x < FW && y < FH)
                probe_ = Value::dict({{Symbol::intern("x"), i(x)},
                                      {Symbol::intern("y"), i(y)},
                                      {Symbol::intern("px"), Value::list({i(x), i(y), i(x + y)})}});
            ctx.ui_changed();
        } else {
            seen.rois.push_back(v);
            ctx.emit(0, v);
        }
    }
    std::optional<Value> ui_state() override
    {
        std::map<Symbol, Value> d{{Symbol::intern("jpeg"), Value::bytes({0xff, 0xd8, 0xff})},
                                  {Symbol::intern("w"), Value::from(FW)},
                                  {Symbol::intern("h"), Value::from(FH)}};
        if (view_)
            d[Symbol::intern("view")] = *view_;
        if (probe_)
            d[Symbol::intern("probe")] = *probe_;
        return Value::dict(std::move(d));
    }

private:
    std::optional<Value> view_, probe_;
};

Registry with_twin()
{
    Registry r = nodes_std::make_registry();
    r.add(NodeDoc("video", "ui", "twin"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<Twin>(
                         Ports().hot("image", PortType::Any, "").outlet("roi", PortType::List, ""))
                  .with_widget("video");
          });
    return r;
}

struct Rig
{
    Engine engine{with_twin(), ClockMode::Virtual};
    hub::Hub hub{hub::HubConfig{std::filesystem::temp_directory_path(), "test", false}, engine};
    LoopbackTransport t{hub, engine, 1, protocol::Role::Editor};
    client::Session s{t, "loop"};
    Editor ed{s};
    Canvas cv{ed};
    hub::Hub::Clock::time_point now = hub::Hub::Clock::now();
    Throttle::Clock::time_point t0 = Throttle::Clock::now(), at = t0;
    NodeId id;

    Rig()
    {
        seen = {};
        cv.clock = [this] { return at; };
        step();
        REQUIRE(ed.add_object("video", {0, 0})); // 320×240: the frame fills it (4:3)
        step();
        id = *ed.selection.begin();
        ed.toggle_run_mode();
        flush();
    }
    void step()
    {
        s.poll();
        ed.sync();
    }
    void flush()
    {
        now += std::chrono::milliseconds(100);
        hub.on_events(engine.drain_events());
        hub.flush(engine, now);
        step();
        // the twin's answers to what the client sent
        engine.advance(std::chrono::milliseconds(1));
        hub.on_events(engine.drain_events());
        now += std::chrono::milliseconds(100);
        hub.flush(engine, now);
        step();
    }
    Rect rect() const { return node_rect(*s.snapshot.node(id), ed.view); }
    Vec2 screen(float fx, float fy) const // frame pixel → screen at zoom 1
    {
        const Rect r = rect();
        return {r.x + fx * r.w / FW, r.y + fy * r.h / FH};
    }
    const Value &state() { return *s.widget_state(id); }
};

} // namespace

TEST_CASE("the view model: fit, anchored zoom, pan, the region", "[video]")
{
    const Rect w{10, 20, 320, 160};
    const Rect f = VideoView::fit(w, 64, 48);
    REQUIRE(f.h == 160);
    REQUIRE(f.w == Catch::Approx(160.0 * 64 / 48));
    REQUIRE(f.x == Catch::Approx(10 + (320 - f.w) / 2));

    VideoView v;
    for (const Vec2 p : {Vec2{f.x + 5, f.y + 7}, Vec2{f.x + f.w - 3, f.y + 100}}) {
        v = {};
        const auto before = v.to_frame(p, w, 64, 48);
        for (const double k : {1.7, 2.5, 3.0, 0.5, 4.0}) {
            v.zoom_at(p, k, w, 64, 48);
            const auto after = v.to_frame(p, w, 64, 48);
            REQUIRE(after->x == Catch::Approx(before->x).margin(1e-3));
            REQUIRE(after->y == Catch::Approx(before->y).margin(1e-3));
        }
    }
    v = {};
    v.zoom_at({f.x + f.w / 2, f.y + f.h / 2}, 1000, w, 64, 48);
    REQUIRE(v.zoom == 32); // [1, 32]
    v.zoom_at({f.x, f.y}, 1e-6, w, 64, 48);
    REQUIRE(v.zoom == 1);
    REQUIRE(to_string(v.view_value(64, 48)) == "0 0 64 48");

    v.zoom_at({f.x + f.w / 2, f.y + f.h / 2}, 4, w, 64, 48);
    REQUIRE(to_string(v.view_value(64, 48)) == "24 18 16 12");
    v.pan({1000, 1000}, w, 64, 48); // held at the frame's corner
    REQUIRE(to_string(v.view_value(64, 48)) == "0 0 16 12");
}

TEST_CASE("the wheel zooms the video with the pixel under the pointer kept", "[video]")
{
    Rig r;
    const Vec2 off = r.ed.view.offset;
    const Vec2 p = r.screen(10.5f, 30.5f);
    const auto before = r.cv.videos[r.id].to_frame(p, r.rect(), FW, FH);
    for (int k = 0; k < 6; ++k) {
        r.at += std::chrono::milliseconds(100);
        r.cv.wheel(p, {0, -40}); // the wheel away from the user, as PatchView gives it
    }
    const VideoView &v = r.cv.videos[r.id];
    REQUIRE(v.zoom > 3);
    const auto after = v.to_frame(p, r.rect(), FW, FH);
    REQUIRE(std::floor(after->x) == std::floor(before->x));
    REQUIRE(std::floor(after->y) == std::floor(before->y));
    REQUIRE(r.ed.view.zoom == 1); // the canvas itself did not zoom or scroll
    REQUIRE(r.ed.view.offset == off);
    r.flush();
    REQUIRE(seen.views.size() == 6);
    REQUIRE(to_string(seen.views.back()) == to_string(v.view_value(FW, FH)));
    REQUIRE(field(r.state(), "view")); // the twin answers with the region it shows

    // the middle button pans the zoomed frame, not the canvas
    const VideoView zoomed = v;
    r.at += std::chrono::milliseconds(100);
    r.cv.press(p, Button::Middle);
    r.cv.move({p.x + 40, p.y});
    r.cv.release({p.x + 40, p.y}, Button::Middle);
    REQUIRE(r.cv.videos[r.id].cx < zoomed.cx);
    REQUIRE(r.ed.view.offset == off);
    // Space + left drag too
    r.cv.space = true;
    r.cv.press(p, Button::Left);
    r.cv.move({p.x, p.y + 40});
    r.cv.release({p.x, p.y + 40}, Button::Left);
    r.cv.space = false;
    REQUIRE(r.cv.videos[r.id].cy < zoomed.cy);
    r.flush();
    REQUIRE(seen.rois.empty());
}

TEST_CASE("view goes out at most 15 times and probe 30 times a second", "[video]")
{
    Rig r;
    const Vec2 c = r.screen(32, 24);
    // 1 s of a wheel and a pointer at 200 events a second
    for (int k = 0; k < 200; ++k) {
        r.at = r.t0 + std::chrono::milliseconds(5 * k);
        r.cv.wheel(c, {0, k % 20 < 10 ? -10.0f : 10.0f});
        r.cv.move({c.x + static_cast<float>(k % 7), c.y});
        r.cv.flush_video();
    }
    r.flush();
    REQUIRE(seen.views.size() <= 15);
    REQUIRE(seen.views.size() >= 14);
    REQUIRE(seen.probes.size() <= 30);
    REQUIRE(seen.probes.size() >= 29);
    // what was held back goes out once the interval passes
    REQUIRE(r.cv.video_pending());
    r.at += std::chrono::milliseconds(100);
    r.cv.flush_video();
    REQUIRE_FALSE(r.cv.video_pending());
}

TEST_CASE("the inspector label is the twin's value of the pixel under the pointer", "[video]")
{
    Rig r;
    r.cv.move(r.screen(10.5f, 20.5f));
    r.flush();
    REQUIRE(probe_label(r.state()) == "10 20 \xc2\xb7 10 20 30");
    REQUIRE(r.cv.video_overlay(r.id).cursor);
    // zoomed in: the pixel follows the view
    for (int k = 0; k < 8; ++k) {
        r.at += std::chrono::milliseconds(100);
        r.cv.wheel(r.screen(32, 24), {0, -40});
    }
    const Vec2 p = r.screen(5, 5);
    const auto at = r.cv.videos[r.id].to_frame(p, r.rect(), FW, FH);
    r.at += std::chrono::milliseconds(100);
    r.cv.move(p);
    r.flush();
    const int x = static_cast<int>(at->x), y = static_cast<int>(at->y);
    REQUIRE(probe_label(r.state()) == std::to_string(x) + " " + std::to_string(y) + " \xc2\xb7 " +
                                          std::to_string(x) + " " + std::to_string(y) + " " +
                                          std::to_string(x + y));
    // gray: one value
    REQUIRE(probe_label(Value::dict(
                {{Symbol::intern("probe"),
                  Value::dict(
                      {{Symbol::intern("x"), Value::from(std::int64_t{1})},
                       {Symbol::intern("y"), Value::from(std::int64_t{2})},
                       {Symbol::intern("px"), Value::list({Value::from(std::int64_t{7})})}})}})) ==
            "1 2 \xc2\xb7 7");
    REQUIRE(probe_label(Value::bang()).empty());
}

TEST_CASE("a rectangle drawn on the video is a ROI in frame pixels, as before", "[video]")
{
    Rig r;
    r.cv.press(r.screen(10.2f, 5.2f), Button::Left);
    r.cv.move(r.screen(20, 10));
    REQUIRE(r.cv.video_overlay(r.id).roi);
    r.cv.move(r.screen(30.5f, 25.5f));
    r.cv.release(r.screen(30.5f, 25.5f), Button::Left);
    REQUIRE_FALSE(r.cv.video_overlay(r.id).roi);
    r.flush();
    REQUIRE(seen.rois.size() == 1);
    REQUIRE(to_string(seen.rois[0]) == "10 5 21 21");

    // past the frame: clipped; under 3×3: nothing
    r.cv.press(r.screen(60, 40), Button::Left);
    r.cv.release({r.rect().x + r.rect().w + 50, r.rect().y + r.rect().h + 50}, Button::Left);
    r.cv.press(r.screen(60, 40), Button::Left);
    r.cv.move({r.rect().x + r.rect().w + 50, r.rect().y + r.rect().h + 50});
    r.cv.release({r.rect().x + r.rect().w + 50, r.rect().y + r.rect().h + 50}, Button::Left);
    r.cv.press(r.screen(5, 5), Button::Left);
    r.cv.move(r.screen(6.5f, 6.5f));
    r.cv.release(r.screen(6.5f, 6.5f), Button::Left);
    r.flush();
    REQUIRE(seen.rois.size() == 2);
    REQUIRE(to_string(seen.rois[1]) == "60 40 4 8");

    // zoomed in, the ROI is still in pixels of the whole frame
    for (int k = 0; k < 6; ++k) {
        r.at += std::chrono::milliseconds(100);
        r.cv.wheel(r.screen(32, 24), {0, -40});
    }
    const VideoView &v = r.cv.videos[r.id];
    const Vec2 a = r.screen(8, 8), b = r.screen(40, 30);
    const auto fa = v.to_frame(a, r.rect(), FW, FH), fb = v.to_frame(b, r.rect(), FW, FH);
    r.cv.press(a, Button::Left);
    r.cv.move(b);
    r.cv.release(b, Button::Left);
    r.flush();
    REQUIRE(seen.rois.size() == 3);
    const auto i = [](double x) { return std::to_string(static_cast<int>(x)); };
    REQUIRE(to_string(seen.rois[2]) == i(std::floor(fa->x)) + " " + i(std::floor(fa->y)) + " " +
                                           i(std::ceil(fb->x) - std::floor(fa->x)) + " " +
                                           i(std::ceil(fb->y) - std::floor(fa->y)));
}

TEST_CASE("in edit mode the video is an ordinary node", "[video]")
{
    Rig r;
    r.ed.toggle_run_mode();
    REQUIRE_FALSE(r.ed.locked());
    r.cv.wheel(r.screen(32, 24), {0, -40});
    REQUIRE(r.cv.videos[r.id].zoom == 1);
    r.flush();
    REQUIRE(seen.views.empty());
}
