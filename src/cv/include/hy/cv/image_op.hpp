// A node that processes frames on its own worker thread (07 §6.2): while the worker is busy, a new
// frame replaces the waiting one (the newest wins). Cold inlets after the image set numeric
// parameters or rectangles. Port of ImageOp in rust:crates/hy-cv/src/ops.rs.
#pragma once

#include <condition_variable>
#include <deque>
#include <expected>
#include <functional>
#include <mutex>
#include <thread>
#include <variant>

#include "hy/cv/frame.hpp"
#include "hy/engine/node.hpp"

namespace hy::cv {

struct Params
{
    std::vector<double> nums;
    std::vector<Rect> rects;
    std::optional<Frame> other; // a second image (cv.match, cv.mask, cv.blend, cv.absdiff)
};

struct Job
{
    Frame frame;
    Timestamp timestamp;
    std::uint64_t n = 0;
    Params params;
};

using Outputs = std::vector<std::pair<std::size_t, Value>>;
/// Runs on the worker thread; may keep state (cv.diff keeps the previous frame).
using OpFn = std::function<std::expected<Outputs, std::string>(Job &)>;

/// What a cold inlet sets.
struct Inlet
{
    enum class Kind { Num, Rects, Image } kind = Kind::Num;
    std::size_t index = 0; // Num: which parameter
};

/// `expected `x y w h` or a list of them, got `…``; bang clears.
std::optional<std::vector<Rect>> rects_of(const Value &v);

class ImageOp final : public Node
{
public:
    ImageOp(std::vector<Inlet> inlets, std::vector<double> nums, OpFn op);
    ~ImageOp() override;

    void on_start(Ctx &ctx) override;
    void on_input(Ctx &ctx, std::size_t inlet, Value v) override;
    void on_async(Ctx &ctx, AsyncMsg msg) override;
    void on_stop() override;
    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    void submit(Job job);

    std::vector<Inlet> inlets_;
    Params params_;
    OpFn op_;
    bool busy_ = false;
    std::optional<Job> pending_;

    // the worker
    std::mutex m_;
    std::condition_variable cv_;
    std::optional<Job> job_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace hy::cv
