// The cv.* nodes beyond the nine of Rust, from one table of operations (ADR-0013). Each row: the
// node's name, argument syntax, description, ports and a function on OpenCV. Frames are cv::Mat
// views of the packed Frame (no copy on the way in).
#include "hy/cv/ops_table.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect.hpp>
#include <opencv2/video.hpp>

#include "hy/cv/image_op.hpp"
#include "hy/cv/ops.hpp"
#include "port_help.hpp"

namespace hy::cv {

namespace {

using Args = std::span<const Value>;

::cv::Mat mat(Frame &f)
{
    return ::cv::Mat(static_cast<int>(f.h), static_cast<int>(f.w), CV_8UC(static_cast<int>(f.ch)),
                     f.data.data());
}

/// A packed 8-bit frame of 1 or 3 channels from any Mat (other depths are saturated).
Frame frame_of(const ::cv::Mat &m)
{
    ::cv::Mat src = m;
    if (src.depth() != CV_8U)
        src.convertTo(src, CV_8U);
    if (src.channels() == 4)
        ::cv::cvtColor(src, src, ::cv::COLOR_BGRA2BGR);
    Frame f(static_cast<std::size_t>(src.cols), static_cast<std::size_t>(src.rows),
            static_cast<std::size_t>(src.channels()));
    ::cv::Mat dst(src.rows, src.cols, src.type(), f.data.data());
    src.copyTo(dst);
    return f;
}

::cv::Mat gray_of(Frame &f)
{
    if (f.ch == 1)
        return mat(f);
    ::cv::Mat g;
    ::cv::cvtColor(mat(f), g, ::cv::COLOR_BGR2GRAY);
    return g;
}

Value image(const ::cv::Mat &m, const Job &j)
{
    return frame_of(m).into_value(j.timestamp, j.n);
}

Value I(std::int64_t x)
{
    return Value::from(x);
}
Value F(double x)
{
    return Value::from(x);
}

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

std::optional<double> attr(const Attrs &a, const char *k)
{
    const auto it = a.find(k);
    return it == a.end() ? std::nullopt : it->second.as_f64();
}

std::optional<std::string> attr_text(const Attrs &a, const char *k)
{
    const auto it = a.find(k);
    return it == a.end() ? std::nullopt : std::optional(text_of(it->second));
}

bool flag(const Attrs &a, const char *k)
{
    const auto it = a.find(k);
    return it != a.end() && it->second.is_truthy();
}

int odd(double k, int min = 1)
{
    int v = std::max(static_cast<int>(std::lround(k)), min);
    return v % 2 ? v : v + 1;
}

/// Numeric arguments with defaults: `argument N must be a number`.
std::expected<std::vector<double>, std::string> nums(Args args, std::vector<double> defaults,
                                                     std::size_t first = 0)
{
    for (std::size_t i = 0; i < defaults.size(); ++i) {
        const std::size_t a = first + i;
        if (a >= args.size())
            break;
        const auto x = args[a].as_f64();
        if (!x)
            return std::unexpected("argument " + std::to_string(a + 1) + " must be a number");
        defaults[i] = *x;
    }
    return defaults;
}

struct Cold
{
    const char *name;
    PortType ty;
    Inlet inlet;
};

struct Made
{
    std::vector<double> nums;
    OpFn op;
};

using Maker = std::function<std::expected<Made, std::string>(Args, const Attrs &)>;

struct Row
{
    const char *name;
    const char *args;
    const char *description;
    std::vector<Cold> cold;
    std::vector<std::pair<const char *, PortType>> outs;
    Maker make;
};

const PortType Img = PortType::Image;
const Inlet num0{Inlet::Kind::Num, 0};
const Inlet image_in{Inlet::Kind::Image, 0};

std::expected<Outputs, std::string> one(const ::cv::Mat &m, const Job &j)
{
    return Outputs{{0, image(m, j)}};
}

int morph_shape(const Attrs &a)
{
    const auto s = attr_text(a, "shape").value_or("rect");
    if (s == "ellipse")
        return ::cv::MORPH_ELLIPSE;
    if (s == "cross")
        return ::cv::MORPH_CROSS;
    return ::cv::MORPH_RECT;
}

Maker morph(int op_fixed)
{
    return [op_fixed](Args args, const Attrs &a) -> std::expected<Made, std::string> {
        auto n = nums(args, {3});
        if (!n)
            return std::unexpected(n.error());
        const int shape = morph_shape(a);
        const int iter = std::max(1, static_cast<int>(attr(a, "iter").value_or(1)));
        return Made{*n, [op_fixed, shape, iter](Job &j) {
                        const int k = std::max(1, static_cast<int>(std::lround(j.params.nums[0])));
                        const auto kernel = ::cv::getStructuringElement(shape, {k, k});
                        ::cv::Mat out;
                        ::cv::morphologyEx(mat(j.frame), out, op_fixed, kernel, {-1, -1}, iter);
                        return one(out, j);
                    }};
    };
}

std::vector<Row> rows()
{
    std::vector<Row> t;
    // ------------------------------------------------------------------ colour and geometry
    t.push_back(
        {"cv.convert",
         "<bgr|gray|hsv|rgb|lab>",
         "Converts the colour space of a BGR image. hsv, rgb and lab keep three channels in "
         "the BGR container (as OpenCV does).",
         {},
         {{"out", Img}},
         [](Args args, const Attrs &) -> std::expected<Made, std::string> {
             const std::string to = args.empty() ? "gray" : text_of(args[0]);
             static const std::map<std::string, int> codes{{"gray", ::cv::COLOR_BGR2GRAY},
                                                           {"hsv", ::cv::COLOR_BGR2HSV},
                                                           {"rgb", ::cv::COLOR_BGR2RGB},
                                                           {"lab", ::cv::COLOR_BGR2Lab},
                                                           {"bgr", -1}};
             const auto it = codes.find(to);
             if (it == codes.end())
                 return std::unexpected("unknown colour space `" + to +
                                        "`: bgr, gray, hsv, rgb, lab");
             const int code = it->second;
             return Made{{}, [code](Job &j) -> std::expected<Outputs, std::string> {
                             ::cv::Mat in = mat(j.frame), out;
                             if (j.frame.ch == 1)
                                 ::cv::cvtColor(mat(j.frame), in, ::cv::COLOR_GRAY2BGR);
                             if (code < 0)
                                 return one(in, j);
                             ::cv::cvtColor(in, out, code);
                             return one(out, j);
                         }};
         }});
    t.push_back({"cv.flip",
                 "[h|v|both]",
                 "Mirrors horizontally (default), vertically or both.",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     const std::string how = args.empty() ? "h" : text_of(args[0]);
                     int code = 1;
                     if (how == "v")
                         code = 0;
                     else if (how == "both")
                         code = -1;
                     else if (how != "h")
                         return std::unexpected("flip `" + how + "`? h, v or both");
                     return Made{{}, [code](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::flip(mat(j.frame), out, code);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.rotate",
                 "<90|180|270>",
                 "Rotates clockwise by 90, 180 or 270 degrees.",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {90});
                     if (!n)
                         return std::unexpected(n.error());
                     const int deg = static_cast<int>(std::lround((*n)[0]));
                     int code;
                     if (deg == 90)
                         code = ::cv::ROTATE_90_CLOCKWISE;
                     else if (deg == 180)
                         code = ::cv::ROTATE_180;
                     else if (deg == 270)
                         code = ::cv::ROTATE_90_COUNTERCLOCKWISE;
                     else
                         return std::unexpected("rotate by 90, 180 or 270, got " +
                                                std::to_string(deg));
                     return Made{{}, [code](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::rotate(mat(j.frame), out, code);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.inrange",
                 "<lo1 lo2 lo3> <hi1 hi2 hi3> [@space hsv]",
                 "Mask (255 inside, 0 outside) of the pixels whose channels lie in [lo, hi]. "
                 "@space hsv (default) or bgr; a gray image uses lo1 and hi1.",
                 {},
                 {{"mask", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto n = nums(args, {0, 0, 0, 255, 255, 255});
                     if (!n)
                         return std::unexpected(n.error());
                     const bool hsv = attr_text(a, "space").value_or("hsv") == "hsv";
                     const auto v = *n;
                     return Made{{}, [v, hsv](Job &j) {
                                     ::cv::Mat in = mat(j.frame), out;
                                     if (j.frame.ch == 1) {
                                         ::cv::inRange(in, ::cv::Scalar(v[0]), ::cv::Scalar(v[3]),
                                                       out);
                                         return one(out, j);
                                     }
                                     if (hsv)
                                         ::cv::cvtColor(mat(j.frame), in, ::cv::COLOR_BGR2HSV);
                                     ::cv::inRange(in, ::cv::Scalar(v[0], v[1], v[2]),
                                                   ::cv::Scalar(v[3], v[4], v[5]), out);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.channel",
                 "<n>",
                 "One channel (0 = blue, 1 = green, 2 = red) as a gray image.",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {0});
                     if (!n)
                         return std::unexpected(n.error());
                     const int c = static_cast<int>((*n)[0]);
                     if (c < 0 || c > 2)
                         return std::unexpected("channel 0, 1 or 2, got " + std::to_string(c));
                     return Made{{}, [c](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::extractChannel(mat(j.frame), out,
                                                          j.frame.ch == 1 ? 0 : c);
                                     return one(out, j);
                                 }};
                 }});
    // ------------------------------------------------------------------------------- filters
    t.push_back({"cv.gaussian",
                 "[ksize=5] [@sigma 0]",
                 "Gaussian blur; the kernel size is made odd. Right inlet: the size.",
                 {{"ksize", PortType::Number, num0}},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto n = nums(args, {5});
                     if (!n)
                         return std::unexpected(n.error());
                     const double sigma = attr(a, "sigma").value_or(0);
                     return Made{*n, [sigma](Job &j) {
                                     const int k = odd(j.params.nums[0]);
                                     ::cv::Mat out;
                                     ::cv::GaussianBlur(mat(j.frame), out, {k, k}, sigma);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.median",
                 "[ksize=5]",
                 "Median blur (salt-and-pepper noise). Right inlet: the size.",
                 {{"ksize", PortType::Number, num0}},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {5});
                     if (!n)
                         return std::unexpected(n.error());
                     return Made{*n, [](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::medianBlur(mat(j.frame), out, odd(j.params.nums[0], 3));
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.bilateral",
                 "[d=9] [@sigma_color 75] [@sigma_space 75]",
                 "Edge-preserving smoothing (bilateral filter).",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto n = nums(args, {9});
                     if (!n)
                         return std::unexpected(n.error());
                     const int d = std::clamp(static_cast<int>((*n)[0]), 1, 25);
                     const double sc = attr(a, "sigma_color").value_or(75),
                                  ss = attr(a, "sigma_space").value_or(75);
                     return Made{{}, [d, sc, ss](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::bilateralFilter(mat(j.frame), out, d, sc, ss);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.sharpen",
                 "[amount=1]",
                 "Unsharp mask: image + amount × (image − blurred).",
                 {{"amount", PortType::Number, num0}},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {1});
                     if (!n)
                         return std::unexpected(n.error());
                     return Made{*n, [](Job &j) {
                                     const double amount = j.params.nums[0];
                                     ::cv::Mat in = mat(j.frame), blurred, out;
                                     ::cv::GaussianBlur(in, blurred, {0, 0}, 1.0);
                                     ::cv::addWeighted(in, 1 + amount, blurred, -amount, 0, out);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.equalize",
                 "",
                 "Histogram equalization of the gray image.",
                 {},
                 {{"out", Img}},
                 [](Args, const Attrs &) -> std::expected<Made, std::string> {
                     return Made{{}, [](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::equalizeHist(gray_of(j.frame), out);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.clahe",
                 "[clip=2] [@tile 8]",
                 "Contrast-limited adaptive histogram equalization of the gray image.",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto n = nums(args, {2});
                     if (!n)
                         return std::unexpected(n.error());
                     const int tile = std::max(1, static_cast<int>(attr(a, "tile").value_or(8)));
                     auto clahe = ::cv::createCLAHE((*n)[0], {tile, tile});
                     return Made{{}, [clahe](Job &j) {
                                     ::cv::Mat out;
                                     clahe->apply(gray_of(j.frame), out);
                                     return one(out, j);
                                 }};
                 }});
    // ---------------------------------------------------------------------------- morphology
    t.push_back({"cv.morph",
                 "<erode|dilate|open|close|gradient|tophat|blackhat> [k=3] [@shape rect] [@iter 1]",
                 "Morphology with a k×k kernel (@shape rect|ellipse|cross).",
                 {{"k", PortType::Number, num0}},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     static const std::map<std::string, int> ops{
                         {"erode", ::cv::MORPH_ERODE},       {"dilate", ::cv::MORPH_DILATE},
                         {"open", ::cv::MORPH_OPEN},         {"close", ::cv::MORPH_CLOSE},
                         {"gradient", ::cv::MORPH_GRADIENT}, {"tophat", ::cv::MORPH_TOPHAT},
                         {"blackhat", ::cv::MORPH_BLACKHAT}};
                     const std::string name = args.empty() ? "open" : text_of(args[0]);
                     const auto it = ops.find(name);
                     if (it == ops.end())
                         return std::unexpected(
                             "unknown morphology `" + name +
                             "`: erode, dilate, open, close, gradient, tophat, blackhat");
                     std::vector<Value> rest(args.size() > 1 ? args.begin() + 1 : args.end(),
                                             args.end());
                     return morph(it->second)(rest, a);
                 }});
    t.push_back({"cv.erode",
                 "[k=3] [@shape rect] [@iter 1]",
                 "Erosion with a k×k kernel.",
                 {{"k", PortType::Number, num0}},
                 {{"out", Img}},
                 morph(::cv::MORPH_ERODE)});
    t.push_back({"cv.dilate",
                 "[k=3] [@shape rect] [@iter 1]",
                 "Dilation with a k×k kernel.",
                 {{"k", PortType::Number, num0}},
                 {{"out", Img}},
                 morph(::cv::MORPH_DILATE)});
    // ------------------------------------------------------------------- thresholds and edges
    t.push_back({"cv.otsu",
                 "[@invert]",
                 "Binary image with the threshold chosen by Otsu's method; outputs the image and "
                 "the level.",
                 {},
                 {{"out", Img}, {"level", PortType::Float}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int type =
                         flag(a, "invert") ? ::cv::THRESH_BINARY_INV : ::cv::THRESH_BINARY;
                     return Made{{}, [type](Job &j) -> std::expected<Outputs, std::string> {
                                     ::cv::Mat out;
                                     const double level = ::cv::threshold(
                                         gray_of(j.frame), out, 0, 255, type | ::cv::THRESH_OTSU);
                                     return Outputs{{0, image(out, j)}, {1, F(level)}};
                                 }};
                 }});
    t.push_back({"cv.adaptive",
                 "[block=11] [c=2] [@method mean] [@invert]",
                 "Adaptive threshold over block×block neighbourhoods (@method mean|gaussian).",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto n = nums(args, {11, 2});
                     if (!n)
                         return std::unexpected(n.error());
                     const int method = attr_text(a, "method").value_or("mean") == "gaussian"
                                            ? ::cv::ADAPTIVE_THRESH_GAUSSIAN_C
                                            : ::cv::ADAPTIVE_THRESH_MEAN_C;
                     const int type =
                         flag(a, "invert") ? ::cv::THRESH_BINARY_INV : ::cv::THRESH_BINARY;
                     const int block = odd((*n)[0], 3);
                     const double c = (*n)[1];
                     return Made{{}, [=](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::adaptiveThreshold(gray_of(j.frame), out, 255, method,
                                                             type, block, c);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.canny",
                 "[lo=50] [hi=150]",
                 "Canny edges (binary). Right inlet: the low threshold.",
                 {{"lo", PortType::Number, num0}},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {50, 150});
                     if (!n)
                         return std::unexpected(n.error());
                     return Made{*n, [](Job &j) {
                                     ::cv::Mat out;
                                     ::cv::Canny(gray_of(j.frame), out, j.params.nums[0],
                                                 j.params.nums[1]);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.sobel",
                 "[@dx 1] [@dy 0] [@ksize 3]",
                 "Sobel derivative of the gray image, absolute value saturated to 8 bits.",
                 {},
                 {{"out", Img}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int dx = static_cast<int>(attr(a, "dx").value_or(1)),
                               dy = static_cast<int>(attr(a, "dy").value_or(0));
                     const int k = odd(attr(a, "ksize").value_or(3));
                     if (dx < 0 || dy < 0 || dx + dy == 0)
                         return std::unexpected("@dx and @dy: one of them must be positive");
                     return Made{{}, [=](Job &j) {
                                     ::cv::Mat d, out;
                                     ::cv::Sobel(gray_of(j.frame), d, CV_16S, dx, dy, k);
                                     ::cv::convertScaleAbs(d, out);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.laplacian",
                 "[@ksize 3]",
                 "Laplacian of the gray image, absolute value saturated to 8 bits.",
                 {},
                 {{"out", Img}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int k = odd(attr(a, "ksize").value_or(3));
                     return Made{{}, [k](Job &j) {
                                     ::cv::Mat d, out;
                                     ::cv::Laplacian(gray_of(j.frame), d, CV_16S, k);
                                     ::cv::convertScaleAbs(d, out);
                                     return one(out, j);
                                 }};
                 }});
    // ---------------------------------------------------------------- contours and features
    t.push_back(
        {"cv.contours",
         "[@min_area 50] [@max 100]",
         "Outer contours of a binary image (non-zero = object), largest first: a list of "
         "{x y w h area cx cy} and their number.",
         {},
         {{"contours", PortType::List}, {"count", PortType::Int}},
         [](Args, const Attrs &a) -> std::expected<Made, std::string> {
             const double min_area = attr(a, "min_area").value_or(50);
             const auto max = static_cast<std::size_t>(std::max(attr(a, "max").value_or(100), 0.0));
             return Made{
                 {}, [=](Job &j) -> std::expected<Outputs, std::string> {
                     std::vector<std::vector<::cv::Point>> cs;
                     ::cv::Mat bin = gray_of(j.frame).clone();
                     ::cv::findContours(bin, cs, ::cv::RETR_EXTERNAL, ::cv::CHAIN_APPROX_SIMPLE);
                     std::vector<std::pair<double, Value>> found;
                     for (const auto &c : cs) {
                         const double area = ::cv::contourArea(c);
                         if (area < min_area)
                             continue;
                         const ::cv::Rect r = ::cv::boundingRect(c);
                         const ::cv::Moments m = ::cv::moments(c);
                         const double cx = m.m00 ? m.m10 / m.m00 : r.x + r.width / 2.0;
                         const double cy = m.m00 ? m.m01 / m.m00 : r.y + r.height / 2.0;
                         found.emplace_back(area, Value::dict({{Symbol::intern("x"), I(r.x)},
                                                               {Symbol::intern("y"), I(r.y)},
                                                               {Symbol::intern("w"), I(r.width)},
                                                               {Symbol::intern("h"), I(r.height)},
                                                               {Symbol::intern("area"), F(area)},
                                                               {Symbol::intern("cx"), F(cx)},
                                                               {Symbol::intern("cy"), F(cy)}}));
                     }
                     std::ranges::stable_sort(
                         found, [](const auto &p, const auto &q) { return p.first > q.first; });
                     std::vector<Value> list;
                     for (std::size_t i = 0; i < found.size() && i < max; ++i)
                         list.push_back(found[i].second);
                     const auto count = static_cast<std::int64_t>(list.size());
                     return Outputs{{0, Value::list(std::move(list))}, {1, I(count)}};
                 }};
         }});
    t.push_back({"cv.circles",
                 "[@min_r 5] [@max_r 0] [@dist 20]",
                 "Circles (Hough transform on the gray image): a list of {x y r}.",
                 {},
                 {{"circles", PortType::List}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int min_r = static_cast<int>(attr(a, "min_r").value_or(5));
                     const int max_r = static_cast<int>(attr(a, "max_r").value_or(0));
                     const double dist = std::max(attr(a, "dist").value_or(20), 1.0);
                     return Made{{}, [=](Job &j) -> std::expected<Outputs, std::string> {
                                     std::vector<::cv::Vec3f> cs;
                                     ::cv::Mat g;
                                     ::cv::medianBlur(gray_of(j.frame), g, 5);
                                     ::cv::HoughCircles(g, cs, ::cv::HOUGH_GRADIENT, 1, dist, 100,
                                                        30, min_r, max_r);
                                     std::vector<Value> list;
                                     for (const auto &c : cs)
                                         list.push_back(
                                             Value::dict({{Symbol::intern("x"), F(c[0])},
                                                          {Symbol::intern("y"), F(c[1])},
                                                          {Symbol::intern("r"), F(c[2])}}));
                                     return Outputs{{0, Value::list(std::move(list))}};
                                 }};
                 }});
    t.push_back({"cv.lines",
                 "[@threshold 50] [@min_len 30] [@gap 10]",
                 "Line segments (probabilistic Hough on Canny edges): a list of [x1 y1 x2 y2].",
                 {},
                 {{"lines", PortType::List}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int th = static_cast<int>(attr(a, "threshold").value_or(50));
                     const double min_len = attr(a, "min_len").value_or(30),
                                  gap = attr(a, "gap").value_or(10);
                     return Made{{}, [=](Job &j) -> std::expected<Outputs, std::string> {
                                     ::cv::Mat e;
                                     ::cv::Canny(gray_of(j.frame), e, 50, 150);
                                     std::vector<::cv::Vec4i> ls;
                                     ::cv::HoughLinesP(e, ls, 1, CV_PI / 180, th, min_len, gap);
                                     std::vector<Value> list;
                                     for (const auto &l : ls)
                                         list.push_back(
                                             Value::list({I(l[0]), I(l[1]), I(l[2]), I(l[3])}));
                                     return Outputs{{0, Value::list(std::move(list))}};
                                 }};
                 }});
    t.push_back({"cv.corners",
                 "[@max 50] [@quality 0.01] [@dist 10]",
                 "Strong corners (Shi–Tomasi): a list of [x y].",
                 {},
                 {{"corners", PortType::List}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int max = std::max(1, static_cast<int>(attr(a, "max").value_or(50)));
                     const double q = attr(a, "quality").value_or(0.01),
                                  d = attr(a, "dist").value_or(10);
                     return Made{{}, [=](Job &j) -> std::expected<Outputs, std::string> {
                                     std::vector<::cv::Point2f> pts;
                                     ::cv::goodFeaturesToTrack(gray_of(j.frame), pts, max, q, d);
                                     std::vector<Value> list;
                                     for (const auto &p : pts)
                                         list.push_back(Value::list({F(p.x), F(p.y)}));
                                     return Outputs{{0, Value::list(std::move(list))}};
                                 }};
                 }});
    t.push_back({"cv.match",
                 "",
                 "Finds the template (right inlet, an image) in the image: {x y score} of the best "
                 "match (normalized correlation, score up to 1).",
                 {{"template", Img, image_in}},
                 {{"match", PortType::Dict}},
                 [](Args, const Attrs &) -> std::expected<Made, std::string> {
                     return Made{
                         {}, [](Job &j) -> std::expected<Outputs, std::string> {
                             if (!j.params.other)
                                 return std::unexpected("no template (right inlet)");
                             ::cv::Mat img = gray_of(j.frame), tpl = gray_of(*j.params.other);
                             if (tpl.cols > img.cols || tpl.rows > img.rows)
                                 return std::unexpected("the template is larger than the image");
                             ::cv::Mat r;
                             ::cv::matchTemplate(img, tpl, r, ::cv::TM_CCOEFF_NORMED);
                             double score = 0;
                             ::cv::Point at;
                             ::cv::minMaxLoc(r, nullptr, &score, nullptr, &at);
                             return Outputs{
                                 {0, Value::dict({{Symbol::intern("x"), I(at.x)},
                                                  {Symbol::intern("y"), I(at.y)},
                                                  {Symbol::intern("score"), F(score)}})}};
                         }};
                 }});
    t.push_back({"cv.qr",
                 "",
                 "Decodes a QR code: outputs its text (nothing when there is none).",
                 {},
                 {{"text", PortType::String}},
                 [](Args, const Attrs &) -> std::expected<Made, std::string> {
                     auto det = std::make_shared<::cv::QRCodeDetector>();
                     return Made{{}, [det](Job &j) -> std::expected<Outputs, std::string> {
                                     const std::string text = det->detectAndDecode(mat(j.frame));
                                     if (text.empty())
                                         return Outputs{};
                                     return Outputs{{0, Value::string(text)}};
                                 }};
                 }});
    // ---------------------------------------------------------------- background and motion
    t.push_back({"cv.bgsub",
                 "[@history 500] [@threshold 16]",
                 "Background subtraction (MOG2): outputs the foreground mask and its share of the "
                 "frame 0..1.",
                 {},
                 {{"mask", Img}, {"foreground", PortType::Float}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     auto bg = ::cv::createBackgroundSubtractorMOG2(
                         std::max(1, static_cast<int>(attr(a, "history").value_or(500))),
                         attr(a, "threshold").value_or(16), false);
                     return Made{{}, [bg](Job &j) -> std::expected<Outputs, std::string> {
                                     ::cv::Mat m;
                                     bg->apply(mat(j.frame), m);
                                     const double share =
                                         m.total() ? static_cast<double>(::cv::countNonZero(m)) /
                                                         static_cast<double>(m.total())
                                                   : 0.0;
                                     return Outputs{{0, image(m, j)}, {1, F(share)}};
                                 }};
                 }});
    t.push_back({"cv.flow",
                 "",
                 "Dense optical flow (Farnebäck) to the previous frame: the mean motion [dx dy] in "
                 "pixels per frame.",
                 {},
                 {{"motion", PortType::List}},
                 [](Args, const Attrs &) -> std::expected<Made, std::string> {
                     auto prev = std::make_shared<::cv::Mat>();
                     return Made{{}, [prev](Job &j) -> std::expected<Outputs, std::string> {
                                     ::cv::Mat g = gray_of(j.frame).clone();
                                     Value v = Value::list({F(0), F(0)});
                                     if (!prev->empty() && prev->size() == g.size()) {
                                         ::cv::Mat flow;
                                         ::cv::calcOpticalFlowFarneback(*prev, g, flow, 0.5, 3, 15,
                                                                        3, 5, 1.2, 0);
                                         const ::cv::Scalar m = ::cv::mean(flow);
                                         v = Value::list({F(m[0]), F(m[1])});
                                     }
                                     *prev = std::move(g);
                                     return Outputs{{0, v}};
                                 }};
                 }});
    // ------------------------------------------------------------- drawing and statistics
    t.push_back({"cv.text",
                 "<text> [@x 10] [@y 30] [@color white] [@scale 1]",
                 "Writes text on the image (@color red|green|blue|yellow|white).",
                 {},
                 {{"out", Img}},
                 [](Args args, const Attrs &a) -> std::expected<Made, std::string> {
                     std::string text;
                     for (std::size_t i = 0; i < args.size(); ++i)
                         text += (i ? " " : "") + text_of(args[i]);
                     const int x = static_cast<int>(attr(a, "x").value_or(10)),
                               y = static_cast<int>(attr(a, "y").value_or(30));
                     const auto c = color(attr_text(a, "color").value_or("white"));
                     const double scale = attr(a, "scale").value_or(1);
                     return Made{{}, [=](Job &j) {
                                     ::cv::Mat out;
                                     if (j.frame.ch == 1)
                                         ::cv::cvtColor(mat(j.frame), out, ::cv::COLOR_GRAY2BGR);
                                     else
                                         out = mat(j.frame).clone();
                                     ::cv::putText(out, text, {x, y}, ::cv::FONT_HERSHEY_SIMPLEX,
                                                   scale, ::cv::Scalar(c[0], c[1], c[2]),
                                                   1 + static_cast<int>(scale), ::cv::LINE_AA);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back({"cv.histogram",
                 "[@bins 32]",
                 "Histogram of each channel (B, G, R or gray): a list of lists of counts.",
                 {},
                 {{"histogram", PortType::List}},
                 [](Args, const Attrs &a) -> std::expected<Made, std::string> {
                     const int bins =
                         std::clamp(static_cast<int>(attr(a, "bins").value_or(32)), 1, 256);
                     return Made{{}, [bins](Job &j) -> std::expected<Outputs, std::string> {
                                     std::vector<::cv::Mat> chans;
                                     ::cv::split(mat(j.frame), chans);
                                     std::vector<Value> out;
                                     for (const ::cv::Mat &c : chans) {
                                         std::vector<std::int64_t> counts(
                                             static_cast<std::size_t>(bins), 0);
                                         for (int y = 0; y < c.rows; ++y)
                                             for (int x = 0; x < c.cols; ++x)
                                                 ++counts[static_cast<std::size_t>(
                                                     c.at<std::uint8_t>(y, x) * bins / 256)];
                                         std::vector<Value> l;
                                         for (const auto n : counts)
                                             l.push_back(I(n));
                                         out.push_back(Value::list(std::move(l)));
                                     }
                                     return Outputs{{0, Value::list(std::move(out))}};
                                 }};
                 }});
    t.push_back({"cv.coverage",
                 "",
                 "Share of non-zero pixels of the gray image, 0..1 (e.g. of a mask).",
                 {},
                 {{"coverage", PortType::Float}},
                 [](Args, const Attrs &) -> std::expected<Made, std::string> {
                     return Made{{}, [](Job &j) -> std::expected<Outputs, std::string> {
                                     const ::cv::Mat g = gray_of(j.frame);
                                     const double share =
                                         g.total() ? static_cast<double>(::cv::countNonZero(g)) /
                                                         static_cast<double>(g.total())
                                                   : 0.0;
                                     return Outputs{{0, F(share)}};
                                 }};
                 }});
    // ----------------------------------------------------------------- combining two frames
    const auto pair_op = [](const char *what, auto fn) {
        return [what, fn](Args, const Attrs &) -> std::expected<Made, std::string> {
            return Made{{}, [what, fn](Job &j) -> std::expected<Outputs, std::string> {
                            if (!j.params.other)
                                return std::unexpected(std::string("no ") + what +
                                                       " (right inlet)");
                            ::cv::Mat a = mat(j.frame), b = mat(*j.params.other), out;
                            return fn(a, b, j);
                        }};
        };
    };
    t.push_back(
        {"cv.mask",
         "",
         "Keeps the image where the mask (right inlet) is non-zero, black elsewhere.",
         {{"mask", Img, image_in}},
         {{"out", Img}},
         pair_op("mask",
                 [](::cv::Mat &a, ::cv::Mat &b, Job &j) -> std::expected<Outputs, std::string> {
                     ::cv::Mat m = b;
                     if (m.channels() == 3)
                         ::cv::cvtColor(b, m, ::cv::COLOR_BGR2GRAY);
                     if (m.size() != a.size())
                         ::cv::resize(m, m, a.size(), 0, 0, ::cv::INTER_NEAREST);
                     ::cv::Mat out = ::cv::Mat::zeros(a.size(), a.type());
                     a.copyTo(out, m);
                     return one(out, j);
                 })});
    t.push_back({"cv.blend",
                 "[alpha=0.5]",
                 "Mixes the image with the right-inlet image: alpha × image + (1 − alpha) × other.",
                 {{"other", Img, image_in}},
                 {{"out", Img}},
                 [](Args args, const Attrs &) -> std::expected<Made, std::string> {
                     auto n = nums(args, {0.5});
                     if (!n)
                         return std::unexpected(n.error());
                     const double alpha = (*n)[0];
                     return Made{{}, [alpha](Job &j) -> std::expected<Outputs, std::string> {
                                     if (!j.params.other)
                                         return std::unexpected("no other image (right inlet)");
                                     ::cv::Mat a = mat(j.frame), b = mat(*j.params.other), out;
                                     if (b.channels() != a.channels())
                                         ::cv::cvtColor(b, b,
                                                        a.channels() == 3 ? ::cv::COLOR_GRAY2BGR
                                                                          : ::cv::COLOR_BGR2GRAY);
                                     if (b.size() != a.size())
                                         ::cv::resize(b, b, a.size());
                                     ::cv::addWeighted(a, alpha, b, 1 - alpha, 0, out);
                                     return one(out, j);
                                 }};
                 }});
    t.push_back(
        {"cv.absdiff",
         "",
         "Absolute difference to the right-inlet image.",
         {{"other", Img, image_in}},
         {{"out", Img}},
         pair_op("other image",
                 [](::cv::Mat &a, ::cv::Mat &b, Job &j) -> std::expected<Outputs, std::string> {
                     ::cv::Mat bb = b;
                     if (bb.channels() != a.channels())
                         ::cv::cvtColor(b, bb,
                                        a.channels() == 3 ? ::cv::COLOR_GRAY2BGR
                                                          : ::cv::COLOR_BGR2GRAY);
                     if (bb.size() != a.size())
                         ::cv::resize(bb, bb, a.size());
                     ::cv::Mat out;
                     ::cv::absdiff(a, bb, out);
                     return one(out, j);
                 })});
    return t;
}

} // namespace

std::size_t register_table(Registry &registry)
{
    std::size_t n = 0;
    for (Row &row : rows()) {
        NodeDoc d(row.name, "cv", row.description);
        d.args = row.args;
        Ports p = Ports{}.hot("image", PortType::Image, port_help("image"));
        std::vector<Inlet> inlets;
        for (const Cold &c : row.cold) {
            p = std::move(p).cold(c.name, c.ty, port_help(c.name));
            inlets.push_back(c.inlet);
        }
        for (const auto &[name, ty] : row.outs)
            p = std::move(p).outlet(name, ty, port_help(name));
        registry.add(std::move(d),
                     [p, inlets, make = std::move(row.make)](
                         Args args, const Attrs &attrs) -> std::expected<Instance, std::string> {
                         auto m = make(args, attrs);
                         if (!m)
                             return std::unexpected(m.error());
                         return Instance::make<ImageOp>(p, inlets, std::move(m->nums),
                                                        std::move(m->op));
                     });
        ++n;
    }
    return n;
}

} // namespace hy::cv
