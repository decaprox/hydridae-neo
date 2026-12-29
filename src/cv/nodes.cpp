// The nodes of hy::cv (07 §6): the nine operations of Rust, image.save / image.record, camera
// (gst-launch-1.0 as a subprocess, ADR-0007) and the video widget with view and probe (X-16).
// Texts follow rust:crates/hy-cv.
#include "hy/cv/nodes.hpp"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

#include "hy/cv/codec.hpp"
#include "hy/cv/image_op.hpp"
#include "hy/cv/ops.hpp"
#include "hy/cv/ops_table.hpp"
#include "port_help.hpp"

extern char **environ;

namespace hy::cv {

namespace {

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

std::expected<double, std::string> num(std::span<const Value> args, std::size_t i, double d)
{
    if (i >= args.size())
        return d;
    if (const auto x = args[i].as_f64())
        return *x;
    return std::unexpected("argument " + std::to_string(i + 1) + " must be a number");
}

std::optional<double> attr_num(const Attrs &attrs, const char *name)
{
    const auto it = attrs.find(name);
    return it == attrs.end() ? std::nullopt : it->second.as_f64();
}

Ports image_ports(std::initializer_list<std::pair<const char *, PortType>> cold,
                  std::initializer_list<std::pair<const char *, PortType>> outs)
{
    Ports p = Ports{}.hot("image", PortType::Image, port_help("image"));
    for (const auto &[n, t] : cold)
        p = std::move(p).cold(n, t, port_help(n));
    for (const auto &[n, t] : outs)
        p = std::move(p).outlet(n, t, port_help(n));
    return p;
}

Value img(Frame f, const Job &j)
{
    return std::move(f).into_value(j.timestamp, j.n);
}

NodeDoc doc(const char *name, const char *description, const char *args)
{
    NodeDoc d(name, "cv", description);
    d.args = args;
    return d;
}

// ------------------------------------------------------------------------------- image.save

struct Saved
{
    std::expected<std::string, std::string> r;
};

class Save final : public Node
{
public:
    Save(std::string pattern, std::optional<double> every)
        : pattern_(std::move(pattern))
        , every_(every)
    {}
    ~Save() override
    {
        if (writer_.joinable())
            writer_.join();
    }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        const ImagePtr *im = v.get_if<ImagePtr>();
        if (!im || !*im) {
            ctx.error("expected an image, got " + std::string(v.type_name()));
            return;
        }
        if (busy_)
            return; // still writing the previous one
        const auto now = std::chrono::steady_clock::now();
        if (every_ && last_ && std::chrono::duration<double>(now - *last_).count() < *every_)
            return;
        last_ = now;
        ++count_;
        const std::string path = expand(pattern_, count_);
        busy_ = true;
        if (writer_.joinable())
            writer_.join();
        writer_ = std::thread([img = *im, path, tx = ctx.sender()] {
            auto r = save_image(*img, path);
            tx.send_value(Saved{r ? std::expected<std::string, std::string>(path)
                                  : std::unexpected(r.error())});
        });
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const Saved *s = payload_cast<Saved>(msg);
        if (!s)
            return;
        busy_ = false;
        if (s->r) {
            ctx.clear_error();
            ctx.set_status(std::to_string(count_) + " saved: " + *s->r);
            ctx.emit(0, Value::string(*s->r));
        } else {
            ctx.error(s->r.error());
        }
    }

private:
    static std::string expand(std::string p, std::uint64_t n)
    {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%06llu", static_cast<unsigned long long>(n));
        for (auto at = p.find("{n}"); at != std::string::npos; at = p.find("{n}"))
            p.replace(at, 3, buf);
        const auto t = std::to_string(Timestamp::now().ns_since_epoch / 1'000'000);
        for (auto at = p.find("{t}"); at != std::string::npos; at = p.find("{t}"))
            p.replace(at, 3, t);
        return p;
    }

    std::string pattern_;
    std::optional<double> every_;
    std::optional<std::chrono::steady_clock::time_point> last_;
    std::uint64_t count_ = 0;
    bool busy_ = false;
    std::thread writer_;
};

// ----------------------------------------------------------------------------------- camera

struct CameraSettings
{
    std::string source = "test";
    std::optional<std::string> pipeline;
    std::size_t width = 640, height = 480;
    std::uint32_t fps = 15;
    std::string pattern = "ball";

    std::string source_part() const
    {
        if (pipeline)
            return *pipeline;
        const std::string &s = source;
        if (s == "test")
            return "videotestsrc is-live=true pattern=" + pattern;
        if (s.starts_with("/dev/video"))
            return "v4l2src device=" + s;
        if (s.starts_with("rtsp://"))
            return "rtspsrc location=" + s + " latency=0 ! decodebin";
        if (s == "libcamera" || s == "picamera")
            return "libcamerasrc";
        return "uridecodebin uri=" + s;
    }
    std::vector<std::string> args() const
    {
        const std::string line = source_part() +
                                 " ! videorate drop-only=true ! videoconvert ! videoscale ! "
                                 "video/x-raw,format=BGR,width=" +
                                 std::to_string(width) + ",height=" + std::to_string(height) +
                                 ",framerate=" + std::to_string(fps) +
                                 "/1 ! fdsink fd=1 sync=false";
        std::vector<std::string> a{"-q"};
        std::size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && line[i] == ' ')
                ++i;
            const auto j = line.find(' ', i);
            if (i < line.size())
                a.push_back(line.substr(i, j == std::string::npos ? std::string::npos : j - i));
            if (j == std::string::npos)
                break;
            i = j;
        }
        return a;
    }
};

std::string gst_launch()
{
    const char *e = std::getenv("HY_GST_LAUNCH");
    return e && *e ? e : "gst-launch-1.0";
}

struct CamMsg
{
    enum class Kind { Frame, Status, Error } kind = Kind::Frame;
    std::string text;
};

/// The reader thread and the subprocess; only the newest frame is kept.
struct CameraShared
{
    std::mutex m;
    std::optional<std::pair<Frame, std::uint64_t>> latest;
    std::atomic<bool> announced{false};
    std::atomic<bool> stop{false};
    pid_t pid = -1;
};

bool read_exact(int fd, std::uint8_t *p, std::size_t n)
{
    std::size_t got = 0;
    while (got < n) {
        const auto k = ::read(fd, p + got, n - got);
        if (k <= 0)
            return false;
        got += static_cast<std::size_t>(k);
    }
    return true;
}

void camera_reader(CameraSettings s, std::shared_ptr<CameraShared> sh, NodeSender tx)
{
    const std::size_t size = s.width * s.height * 3;
    std::uint64_t n = 0;
    while (!sh->stop) {
        int out[2], err[2];
        if (::pipe2(out, O_CLOEXEC) != 0 || ::pipe2(err, O_CLOEXEC) != 0) {
            tx.send_value(
                CamMsg{CamMsg::Kind::Error, std::string("pipe: ") + std::strerror(errno)});
            return;
        }
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, out[1], 1);
        posix_spawn_file_actions_adddup2(&fa, err[1], 2);
        const std::string prog = gst_launch();
        std::vector<std::string> args = s.args();
        std::vector<char *> argv{const_cast<char *>(prog.c_str())};
        for (std::string &a : args)
            argv.push_back(a.data());
        argv.push_back(nullptr);
        pid_t pid = -1;
        const int rc = posix_spawnp(&pid, prog.c_str(), &fa, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&fa);
        ::close(out[1]);
        ::close(err[1]);
        if (rc != 0) {
            ::close(out[0]);
            ::close(err[0]);
            tx.send_value(
                CamMsg{CamMsg::Kind::Error, "cannot run " + prog + ": " + std::strerror(rc)});
            return;
        }
        {
            std::lock_guard l(sh->m);
            sh->pid = pid;
        }
        tx.send_value(CamMsg{CamMsg::Kind::Status, std::to_string(s.width) + "x" +
                                                       std::to_string(s.height) + "@" +
                                                       std::to_string(s.fps) + " " + s.source});
        std::vector<std::uint8_t> buf(size);
        while (read_exact(out[0], buf.data(), size)) {
            ++n;
            Frame f(s.width, s.height, 3);
            f.data = buf;
            {
                std::lock_guard l(sh->m);
                sh->latest = {std::move(f), n};
            }
            if (!sh->announced.exchange(true) && !tx.send_value(CamMsg{CamMsg::Kind::Frame, {}}))
                break;
        }
        ::close(out[0]);
        std::string text;
        char tmp[512];
        for (ssize_t k; (k = ::read(err[0], tmp, sizeof tmp)) > 0;)
            text.append(tmp, static_cast<std::size_t>(k));
        ::close(err[0]);
        int status = 0;
        ::waitpid(pid, &status, 0);
        {
            std::lock_guard l(sh->m);
            sh->pid = -1;
        }
        if (sh->stop)
            return;
        std::string last = "pipeline ended";
        std::size_t end = text.size();
        while (end > 0) {
            const auto start = text.rfind('\n', end - 1);
            const std::string line =
                text.substr(start == std::string::npos ? 0 : start + 1,
                            end - (start == std::string::npos ? 0 : start + 1));
            if (line.find_first_not_of(" \t\r") != std::string::npos) {
                last = line;
                break;
            }
            if (start == std::string::npos)
                break;
            end = start;
        }
        if (!tx.send_value(CamMsg{CamMsg::Kind::Error, last}))
            return;
        for (int i = 0; i < 20 && !sh->stop; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

class Camera final : public Node
{
public:
    Camera(CameraSettings s, bool autostart)
        : s_(std::move(s))
        , autostart_(autostart)
    {}
    ~Camera() override { halt(); }

    void on_start(Ctx &ctx) override
    {
        if (autostart_)
            start(ctx);
    }
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        const Symbol *s = v.get_if<Symbol>();
        if ((s && s->view() == "stop") || v.as_f64() == 0.0)
            stop(ctx);
        else
            start(ctx);
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        const CamMsg *m = payload_cast<CamMsg>(msg);
        if (!m)
            return;
        switch (m->kind) {
        case CamMsg::Kind::Frame: {
            if (!sh_)
                return;
            std::optional<std::pair<Frame, std::uint64_t>> latest;
            {
                std::lock_guard l(sh_->m);
                latest = std::exchange(sh_->latest, std::nullopt);
            }
            sh_->announced = false;
            if (latest)
                ctx.emit(0, std::move(latest->first).into_value(ctx.wall_time(), latest->second));
            break;
        }
        case CamMsg::Kind::Status:
            ctx.clear_error();
            ctx.set_status(m->text);
            break;
        case CamMsg::Kind::Error:
            ctx.set_status("error");
            ctx.error(m->text);
            break;
        }
    }
    void on_stop() override { halt(); }

private:
    void start(Ctx &ctx)
    {
        if (sh_)
            return;
        sh_ = std::make_shared<CameraShared>();
        reader_ = std::thread(camera_reader, s_, sh_, ctx.sender());
        ctx.set_status("starting");
    }
    void stop(Ctx &ctx)
    {
        halt();
        ctx.set_status("stopped");
    }
    void halt()
    {
        if (!sh_)
            return;
        sh_->stop = true;
        {
            std::lock_guard l(sh_->m);
            if (sh_->pid > 0)
                ::kill(sh_->pid, SIGKILL);
        }
        if (reader_.joinable())
            reader_.join();
        sh_.reset();
    }

    CameraSettings s_;
    bool autostart_;
    std::shared_ptr<CameraShared> sh_;
    std::thread reader_;
};

// ------------------------------------------------------------------------------------ video

struct Encoded
{
    std::expected<std::vector<std::uint8_t>, std::string> jpeg;
    std::size_t w = 0, h = 0; // the source frame
    std::optional<Rect> view; // the region encoded
};

class Video final : public Node
{
public:
    Video(std::size_t max_w, int quality)
        : max_w_(max_w)
        , quality_(quality)
    {}
    ~Video() override { halt(); }

    void on_start(Ctx &ctx) override
    {
        thread_ = std::thread([this, back = ctx.sender()] {
            while (true) {
                std::shared_ptr<const Frame> f;
                std::optional<Rect> view;
                {
                    std::unique_lock l(m_);
                    cv_.wait(l, [this] { return stop_ || job_; });
                    if (stop_)
                        return;
                    f = std::exchange(job_, nullptr);
                    view = job_view_;
                }
                Encoded e;
                e.w = f->w;
                e.h = f->h;
                e.view = view;
                const Frame region = view ? f->crop(*view) : *f;
                e.jpeg = encode_jpeg(region.to_rgb(max_w_), quality_);
                if (!back.send_value(std::move(e)))
                    return;
            }
        });
    }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        const ImagePtr *im = v.get_if<ImagePtr>();
        if (!im || !*im) {
            ctx.error("expected an image, got " + std::string(v.type_name()));
            return;
        }
        auto f = Frame::from_image(**im);
        if (!f) {
            ctx.error(f.error());
            return;
        }
        last_ = std::make_shared<const Frame>(std::move(*f));
        if (busy_)
            pending_ = true; // only the newest frame waits
        else
            submit();
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        Encoded *e = nullptr;
        if (auto *box = dynamic_cast<PayloadBox<Encoded> *>(msg.get()))
            e = &box->value;
        if (!e)
            return;
        busy_ = false;
        if (e->jpeg) {
            shown_view_ = e->view;
            shown_ = std::move(*e);
            ctx.clear_error();
            ctx.ui_changed();
        } else {
            ctx.error(e->jpeg.error());
        }
        if (pending_) {
            pending_ = false;
            submit();
        }
    }

    void on_ui(Ctx &ctx, Value v) override
    {
        if (const DictPtr *d = v.get_if<DictPtr>(); d && *d) {
            if (const auto it = (*d)->find(Symbol::intern("view")); it != (*d)->end()) {
                view_ = Rect::from_value(it->second);
                if (last_ && !busy_)
                    submit();
                else if (last_)
                    pending_ = true;
            }
            if (const auto it = (*d)->find(Symbol::intern("probe")); it != (*d)->end()) {
                probe_ = probe(it->second);
                ctx.ui_changed();
            }
            return;
        }
        if (!shown_)
            return;
        if (auto r = Rect::from_value(v)) {
            const Rect c = r->clip(shown_->w, shown_->h);
            const auto i = [](std::size_t x) { return Value::from(static_cast<std::int64_t>(x)); };
            ctx.emit(0, Value::list({i(c.x), i(c.y), i(c.w), i(c.h)}));
        }
    }

    std::optional<Value> ui_state() override
    {
        if (!shown_ || !shown_->jpeg)
            return std::nullopt;
        std::map<Symbol, Value> d{
            {Symbol::intern("jpeg"), Value::bytes(*shown_->jpeg)},
            {Symbol::intern("w"), Value::from(static_cast<std::int64_t>(shown_->w))},
            {Symbol::intern("h"), Value::from(static_cast<std::int64_t>(shown_->h))},
        };
        if (shown_view_) {
            const auto i = [](std::size_t x) { return Value::from(static_cast<std::int64_t>(x)); };
            d[Symbol::intern("view")] = Value::list(
                {i(shown_view_->x), i(shown_view_->y), i(shown_view_->w), i(shown_view_->h)});
        }
        if (probe_)
            d[Symbol::intern("probe")] = *probe_;
        return Value::dict(std::move(d));
    }

    void on_stop() override { halt(); }
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    void submit()
    {
        std::optional<Rect> v;
        if (view_)
            v = view_->clip(last_->w, last_->h);
        if (v && (v->w == 0 || v->h == 0))
            v.reset();
        {
            std::lock_guard l(m_);
            job_ = last_;
            job_view_ = v;
        }
        cv_.notify_all();
        busy_ = true;
    }

    /// `{x, y, px}` of the raw last frame; nothing outside it.
    std::optional<Value> probe(const Value &at) const
    {
        const ListPtr *l = at.get_if<ListPtr>();
        if (!last_ || !l || !*l || (*l)->size() != 2)
            return std::nullopt;
        const auto x = (**l)[0].as_f64(), y = (**l)[1].as_f64();
        if (!x || !y || *x < 0 || *y < 0)
            return std::nullopt;
        const auto px = static_cast<std::size_t>(*x), py = static_cast<std::size_t>(*y);
        if (px >= last_->w || py >= last_->h)
            return std::nullopt;
        std::vector<Value> values;
        for (std::size_t c = 0; c < last_->ch; ++c)
            values.push_back(Value::from(
                static_cast<std::int64_t>(last_->data[(py * last_->w + px) * last_->ch + c])));
        return Value::dict({{Symbol::intern("x"), Value::from(static_cast<std::int64_t>(px))},
                            {Symbol::intern("y"), Value::from(static_cast<std::int64_t>(py))},
                            {Symbol::intern("px"), Value::list(std::move(values))}});
    }

    void halt()
    {
        {
            std::lock_guard l(m_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable())
            thread_.join();
    }

    std::size_t max_w_;
    int quality_;
    bool busy_ = false, pending_ = false;
    std::shared_ptr<const Frame> last_;
    std::optional<Encoded> shown_;
    std::optional<Rect> view_, shown_view_;
    std::optional<Value> probe_;

    std::mutex m_;
    std::condition_variable cv_;
    std::shared_ptr<const Frame> job_;
    std::optional<Rect> job_view_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace

namespace {
/// The cameras present now (X-30): the test source, every V4L2 capture device (the first node of
/// each: the others carry metadata) with its name, libcamera.
std::vector<Choice> camera_sources()
{
    std::vector<Choice> out{{"test", "test — a generated picture"}};
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<std::pair<int, Choice>> found;
    for (const auto &d : fs::directory_iterator("/sys/class/video4linux", ec)) {
        const std::string node = d.path().filename().string(); // video0
        if (!node.starts_with("video"))
            continue;
        const auto read = [&](const char *f) {
            std::ifstream in(d.path() / f);
            std::string s;
            std::getline(in, s);
            return s;
        };
        if (const std::string index = read("index"); !index.empty() && index != "0")
            continue;
        const std::string name = read("name");
        const int n = std::atoi(node.c_str() + 5);
        found.emplace_back(
            n, Choice{"/dev/" + node, "/dev/" + node + (name.empty() ? "" : " — " + name)});
    }
    std::ranges::sort(found, {}, &std::pair<int, Choice>::first);
    for (auto &[n, c] : found)
        out.push_back(std::move(c));
    out.push_back({"libcamera", "libcamera — the first libcamera camera"});
    return out;
}
} // namespace

void register_nodes(Registry &r)
{
    r.add_choices("camera", "@source", camera_sources);
    r.add_choices("camera", "@pattern", [] {
        std::vector<Choice> out;
        for (const char *p : {"ball", "smpte", "snow", "black", "white", "red", "green", "blue",
                              "checkers-8", "circular", "zone-plate", "gradient"})
            out.push_back({p, {}});
        return out;
    });
    NodeDoc cam(
        "camera", "cv",
        "Camera frames via GStreamer. @source test | /dev/videoN | rtsp://… | libcamera (or "
        "@pipeline …), @width @height @fps (640×480@15), @pattern for test. Inlet: start, "
        "stop (0). Only the newest frame is delivered: a slow patch skips frames instead of "
        "lagging.");
    cam.args = "[@source test] [@width 640] [@height 480] [@fps 15]";
    r.add(std::move(cam),
          [](std::span<const Value>, const Attrs &attrs) -> std::expected<Instance, std::string> {
              CameraSettings s;
              const auto get = [&attrs](const char *k) -> std::optional<std::string> {
                  const auto it = attrs.find(k);
                  return it == attrs.end() ? std::nullopt : std::optional(text_of(it->second));
              };
              const auto inum = [&attrs](const char *k, std::int64_t d) {
                  const auto it = attrs.find(k);
                  return it != attrs.end() && it->second.is_number() ? it->second.to_i64_lossy()
                                                                     : d;
              };
              if (inum("width", 640) < 0)
                  return std::unexpected("bad width");
              if (inum("height", 480) < 0)
                  return std::unexpected("bad height");
              if (inum("fps", 15) < 0)
                  return std::unexpected("bad fps");
              s.width = std::max<std::size_t>(static_cast<std::size_t>(inum("width", 640)), 8);
              s.height = std::max<std::size_t>(static_cast<std::size_t>(inum("height", 480)), 8);
              s.fps = std::max<std::uint32_t>(static_cast<std::uint32_t>(inum("fps", 15)), 1);
              s.source = get("source").value_or("test");
              s.pipeline = get("pipeline");
              s.pattern = get("pattern").value_or("ball");
              const auto a = attrs.find("autostart");
              const bool autostart = a == attrs.end() || a->second.is_truthy();
              return Instance::make<Camera>(Ports{}
                                                .hot("control", PortType::Any, "start, stop")
                                                .outlet("frame", PortType::Image, "BGR image"),
                                            std::move(s), autostart);
          });

    NodeDoc video("video", "ui",
                  "Shows images in clients (JPEG, ≤30 fps, scaled to @width, @quality). Drag a "
                  "rectangle on it (locked patch or panel) to output a ROI `x y w h` in image "
                  "pixels.");
    video.args = "[@width 640] [@quality 70]";
    r.add(std::move(video),
          [](std::span<const Value>, const Attrs &attrs) -> std::expected<Instance, std::string> {
              const double w = std::clamp(attr_num(attrs, "width").value_or(640.0), 16.0, 4096.0);
              const double q = std::clamp(attr_num(attrs, "quality").value_or(70.0), 10.0, 100.0);
              return Instance::make<Video>(
                         Ports{}
                             .hot("image", PortType::Image, port_help("image"))
                             .outlet("roi", PortType::List, "rectangle drawn by the user"),
                         static_cast<std::size_t>(w), static_cast<int>(q))
                  .with_widget("video");
          });

    const PortType I = PortType::Image;
    r.add(doc("cv.gray", "Converts to grayscale.", ""),
          [I](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<ImageOp>(
                  image_ports({}, {{"out", I}}), std::vector<Inlet>{}, std::vector<double>{},
                  OpFn([](Job &j) -> std::expected<Outputs, std::string> {
                      return Outputs{{0, img(j.frame.gray(), j)}};
                  }));
          });
    r.add(doc("cv.resize", "Resizes (bilinear). Height 0 keeps the aspect ratio.",
              "<width> [height=0]"),
          [I](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              auto w = num(args, 0, 320.0);
              if (!w)
                  return std::unexpected(w.error());
              auto h = num(args, 1, 0.0);
              if (!h)
                  return std::unexpected(h.error());
              OpFn op = [](Job &j) -> std::expected<Outputs, std::string> {
                  const auto nw = static_cast<std::size_t>(std::max(j.params.nums[0], 1.0));
                  const std::size_t nh =
                      j.params.nums[1] >= 1.0
                          ? static_cast<std::size_t>(j.params.nums[1])
                          : std::max<std::size_t>(
                                j.frame.h * nw / std::max<std::size_t>(j.frame.w, 1), 1);
                  return Outputs{{0, img(j.frame.resize(nw, nh), j)}};
              };
              return Instance::make<ImageOp>(
                  image_ports({{"width", PortType::Number}, {"height", PortType::Number}},
                              {{"out", I}}),
                  std::vector<Inlet>{{Inlet::Kind::Num, 0}, {Inlet::Kind::Num, 1}},
                  std::vector<double>{*w, *h}, std::move(op));
          });
    r.add(
        doc("cv.crop",
            "Crops to `x y w h` (arguments or the right inlet, e.g. a ROI from the video widget).",
            "[x y w h]"),
        [I](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
            std::optional<Rect> initial;
            if (args.size() == 4)
                initial =
                    Rect::from_value(Value::list(std::vector<Value>(args.begin(), args.end())));
            OpFn op = [initial](Job &j) -> std::expected<Outputs, std::string> {
                const Rect roi = !j.params.rects.empty()
                                     ? j.params.rects.front()
                                     : initial.value_or(Rect{0, 0, j.frame.w, j.frame.h});
                return Outputs{{0, img(j.frame.crop(roi), j)}};
            };
            return Instance::make<ImageOp>(image_ports({{"roi", PortType::List}}, {{"out", I}}),
                                           std::vector<Inlet>{{Inlet::Kind::Rects, 0}},
                                           std::vector<double>{}, std::move(op));
        });
    r.add(doc("cv.threshold", "Binary image: 255 where luma ≥ level, else 0. @invert",
              "[level=128] [@invert]"),
          [I](std::span<const Value> args,
              const Attrs &attrs) -> std::expected<Instance, std::string> {
              const auto inv = attrs.find("invert");
              const bool invert = inv != attrs.end() && inv->second.is_truthy();
              auto level = num(args, 0, 128.0);
              if (!level)
                  return std::unexpected(level.error());
              OpFn op = [invert](Job &j) -> std::expected<Outputs, std::string> {
                  return Outputs{{0, img(threshold(j.frame, j.params.nums[0], invert), j)}};
              };
              return Instance::make<ImageOp>(
                  image_ports({{"level", PortType::Number}}, {{"out", I}}),
                  std::vector<Inlet>{{Inlet::Kind::Num, 0}}, std::vector<double>{*level},
                  std::move(op));
          });
    r.add(doc("cv.blur", "Box blur with the given radius in pixels.", "[radius=2]"),
          [I](std::span<const Value> args, const Attrs &) -> std::expected<Instance, std::string> {
              auto radius = num(args, 0, 2.0);
              if (!radius)
                  return std::unexpected(radius.error());
              OpFn op = [](Job &j) -> std::expected<Outputs, std::string> {
                  return Outputs{{0, img(blur(j.frame, static_cast<std::size_t>(std::clamp(
                                                           j.params.nums[0], 0.0, 50.0))),
                                         j)}};
              };
              return Instance::make<ImageOp>(
                  image_ports({{"radius", PortType::Number}}, {{"out", I}}),
                  std::vector<Inlet>{{Inlet::Kind::Num, 0}}, std::vector<double>{*radius},
                  std::move(op));
          });
    r.add(doc("cv.edges", "Edge strength (Sobel), grayscale.", ""),
          [I](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<ImageOp>(
                  image_ports({}, {{"out", I}}), std::vector<Inlet>{}, std::vector<double>{},
                  OpFn([](Job &j) -> std::expected<Outputs, std::string> {
                      return Outputs{{0, img(edges(j.frame), j)}};
                  }));
          });
    r.add(doc("cv.diff",
              "Difference to the previous frame: outputs the difference image and the motion level "
              "0..1 (mean change).",
              ""),
          [I](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              auto prev = std::make_shared<std::optional<Frame>>();
              OpFn op = [prev](Job &j) -> std::expected<Outputs, std::string> {
                  Frame g = j.frame.gray();
                  Frame out(g.w, g.h, 1);
                  if (*prev && (*prev)->w == g.w && (*prev)->h == g.h)
                      for (std::size_t i = 0; i < g.data.size(); ++i)
                          out.data[i] = static_cast<std::uint8_t>(
                              std::abs(int{g.data[i]} - int{(*prev)->data[i]}));
                  double sum = 0;
                  for (const auto x : out.data)
                      sum += x;
                  const double level =
                      sum /
                      (static_cast<double>(std::max<std::size_t>(out.data.size(), 1)) * 255.0);
                  *prev = std::move(g);
                  return Outputs{{0, img(std::move(out), j)}, {1, Value::from(level)}};
              };
              return Instance::make<ImageOp>(
                  image_ports({}, {{"diff", I}, {"motion", PortType::Float}}), std::vector<Inlet>{},
                  std::vector<double>{}, std::move(op));
          });
    r.add(
        doc("cv.stats",
            "Brightness (mean luma 0..255) and {mean, min, max} per channel (BGR) in a ROI (right "
            "inlet `x y w h`; whole frame by default).",
            ""),
        [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
            OpFn op = [](Job &j) -> std::expected<Outputs, std::string> {
                std::optional<Rect> roi;
                if (!j.params.rects.empty())
                    roi = j.params.rects.front();
                auto [means, lo, hi, luma] = stats(j.frame, roi);
                std::vector<Value> m;
                for (const double x : means)
                    m.push_back(Value::from(x));
                return Outputs{
                    {0, Value::from(luma)},
                    {1, Value::dict({{Symbol::intern("mean"), Value::list(std::move(m))},
                                     {Symbol::intern("min"), Value::from(std::int64_t{lo})},
                                     {Symbol::intern("max"), Value::from(std::int64_t{hi})}})}};
            };
            return Instance::make<ImageOp>(
                image_ports({{"roi", PortType::List}},
                            {{"brightness", PortType::Float}, {"stats", PortType::Dict}}),
                std::vector<Inlet>{{Inlet::Kind::Rects, 0}}, std::vector<double>{}, std::move(op));
        });
    r.add(doc("cv.draw",
              "Draws rectangles (right inlet: `x y w h` or a list of them) on the image. @color "
              "red|green|blue|yellow|white @thickness",
              "[@color red] [@thickness 2]"),
          [I](std::span<const Value>, const Attrs &attrs) -> std::expected<Instance, std::string> {
              const auto c = attrs.find("color");
              const auto bgr = color(c == attrs.end() ? std::string() : to_string(c->second));
              const auto th = static_cast<std::size_t>(
                  std::clamp(attr_num(attrs, "thickness").value_or(2.0), 1.0, 20.0));
              OpFn op = [bgr, th](Job &j) -> std::expected<Outputs, std::string> {
                  return Outputs{{0, img(draw(j.frame, j.params.rects, bgr, th), j)}};
              };
              return Instance::make<ImageOp>(image_ports({{"rects", PortType::List}}, {{"out", I}}),
                                             std::vector<Inlet>{{Inlet::Kind::Rects, 0}},
                                             std::vector<double>{}, std::move(op));
          });

    NodeDoc save(
        "image.save", "cv",
        "Saves incoming images (JPEG or PNG by extension). `{n}` in the path is a counter, "
        "`{t}` the time in ms. Outputs the path.");
    save.args = "<path> [@every seconds]";
    r.add(std::move(save),
          [](std::span<const Value> args,
             const Attrs &attrs) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("path expected, e.g. shots/frame-{n}.jpg");
              return Instance::make<Save>(Ports{}
                                              .hot("image", PortType::Image, port_help("image"))
                                              .outlet("path", PortType::String, "the file written"),
                                          text_of(args[0]), attr_num(attrs, "every"));
          });
    NodeDoc record("image.record", "cv",
                   "Time-lapse: saves a frame every @every seconds (default 10) as "
                   "<dir>/frame-NNNNNN.jpg.");
    record.args = "<directory> [@every 10]";
    r.add(std::move(record),
          [](std::span<const Value> args,
             const Attrs &attrs) -> std::expected<Instance, std::string> {
              if (args.empty())
                  return std::unexpected("directory expected");
              return Instance::make<Save>(Ports{}
                                              .hot("image", PortType::Image, port_help("image"))
                                              .outlet("path", PortType::String, "the file written"),
                                          to_string(args[0]) + "/frame-{n}.jpg",
                                          std::max(attr_num(attrs, "every").value_or(10.0), 0.0));
          });
    register_table(r); // ADR-0013: the rest of cv.*
}

} // namespace hy::cv
