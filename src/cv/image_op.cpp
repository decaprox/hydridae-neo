#include "hy/cv/image_op.hpp"

namespace hy::cv {

namespace {

struct Result
{
    std::expected<Outputs, std::string> r;
};

} // namespace

std::optional<std::vector<Rect>> rects_of(const Value &v)
{
    if (auto r = Rect::from_value(v))
        return std::vector{*r};
    if (v.get_if<Bang>())
        return std::vector<Rect>{};
    if (const ListPtr *l = v.get_if<ListPtr>(); l && *l) {
        std::vector<Rect> out;
        for (const Value &x : **l) {
            auto r = Rect::from_value(x);
            if (!r)
                return std::nullopt;
            out.push_back(*r);
        }
        return out;
    }
    return std::nullopt;
}

ImageOp::ImageOp(std::vector<Inlet> inlets, std::vector<double> nums, OpFn op)
    : inlets_(std::move(inlets))
    , params_{std::move(nums), {}, std::nullopt}
    , op_(std::move(op))
{}

ImageOp::~ImageOp()
{
    on_stop();
}

void ImageOp::on_start(Ctx &ctx)
{
    if (thread_.joinable())
        return;
    thread_ = std::thread([this, back = ctx.sender()] {
        while (true) {
            Job j;
            {
                std::unique_lock l(m_);
                cv_.wait(l, [this] { return stop_ || job_; });
                if (stop_)
                    return;
                j = std::move(*job_);
                job_.reset();
            }
            Result r;
            try {
                r.r = op_(j);
            } catch (const std::exception &e) {
                r.r = std::unexpected(std::string(e.what()));
            }
            if (!back.send_value(std::move(r)))
                return;
        }
    });
}

void ImageOp::on_stop()
{
    {
        std::lock_guard l(m_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void ImageOp::submit(Job job)
{
    {
        std::lock_guard l(m_);
        job_ = std::move(job);
    }
    cv_.notify_all();
    busy_ = true;
}

void ImageOp::on_input(Ctx &ctx, std::size_t inlet, Value v)
{
    if (inlet > 0) {
        if (inlet - 1 >= inlets_.size())
            return;
        const Inlet &in = inlets_[inlet - 1];
        switch (in.kind) {
        case Inlet::Kind::Num:
            if (const auto x = v.as_f64())
                params_.nums[in.index] = *x;
            else
                ctx.error("number expected, got `" + to_string(v) + "`");
            break;
        case Inlet::Kind::Rects:
            if (auto r = rects_of(v))
                params_.rects = std::move(*r);
            else
                ctx.error("expected `x y w h` or a list of them, got `" + to_string(v) + "`");
            break;
        case Inlet::Kind::Image:
            if (const ImagePtr *img = v.get_if<ImagePtr>(); img && *img) {
                auto f = Frame::from_image(**img);
                if (f)
                    params_.other = std::move(*f);
                else
                    ctx.error(f.error());
            } else {
                ctx.error("expected an image, got " + std::string(v.type_name()));
            }
            break;
        }
        return;
    }
    const ImagePtr *img = v.get_if<ImagePtr>();
    if (!img || !*img) {
        ctx.error("expected an image, got " + std::string(v.type_name()));
        return;
    }
    auto f = Frame::from_image(**img);
    if (!f) {
        ctx.error(f.error());
        return;
    }
    Job job{std::move(*f), (*img)->timestamp, (*img)->frame, params_};
    if (busy_)
        pending_ = std::move(job);
    else
        submit(std::move(job));
}

void ImageOp::on_async(Ctx &ctx, AsyncMsg msg)
{
    Result *r = nullptr;
    if (auto *box = dynamic_cast<PayloadBox<Result> *>(msg.get()))
        r = &box->value;
    if (!r)
        return;
    busy_ = false;
    if (r->r) {
        ctx.clear_error();
        for (auto it = r->r->rbegin(); it != r->r->rend(); ++it) // right to left, as in Rust
            ctx.emit(it->first, std::move(it->second));
    } else {
        ctx.error(r->r.error());
    }
    if (pending_) {
        Job j = std::move(*pending_);
        pending_.reset();
        submit(std::move(j));
    }
}

} // namespace hy::cv
