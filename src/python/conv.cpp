#include "hy/python/conv.hpp"

#include <map>

#include <pybind11/numpy.h>

namespace hy::python {

namespace {

/// A read-only ndarray over `ptr`, keeping `keep` (a copy of the owner) alive.
template <class Keep>
py::object borrowed_array(const char *dtype, std::vector<py::ssize_t> shape,
                          std::vector<py::ssize_t> strides, const void *ptr, Keep keep)
{
    auto *owner = new Keep(std::move(keep));
    py::capsule base(owner, [](void *p) { delete static_cast<Keep *>(p); });
    py::array arr(py::dtype(dtype), std::move(shape), std::move(strides), ptr, base);
    arr.attr("setflags")(py::arg("write") = false);
    return arr;
}

py::object array_to_py(const Array &a)
{
    if (!sdk().numpy) { // a hydridae.Array: a list that goes out as an array again
        py::list items;
        const bool ints = a.kind() == Array::Kind::I64 || a.kind() == Array::Kind::U8;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const double x = *a.get_f64(i);
            if (a.kind() == Array::Kind::Bool)
                items.append(py::bool_(x != 0));
            else if (ints)
                items.append(py::int_(static_cast<std::int64_t>(x)));
            else
                items.append(x);
        }
        static constexpr const char *kinds[] = {"f64", "f32", "i64", "u8", "bool"};
        return sdk().array(items, kinds[static_cast<int>(a.kind())]);
    }
    return std::visit(
        [&a](const auto &vec) -> py::object {
            using V = std::decay_t<decltype(vec)>;
            const auto n = static_cast<py::ssize_t>(a.size());
            if constexpr (std::is_same_v<V, BoolVec>)
                return borrowed_array("?", {n}, {1}, vec.v.data(), a);
            else {
                using T = typename V::value_type;
                const char *dt = std::is_same_v<T, double>         ? "<f8"
                                 : std::is_same_v<T, float>        ? "<f4"
                                 : std::is_same_v<T, std::int64_t> ? "<i8"
                                                                   : "u1";
                return borrowed_array(dt, {n}, {static_cast<py::ssize_t>(sizeof(T))}, vec.data(),
                                      a);
            }
        },
        a.data());
}

py::object image_to_py(const ImagePtr &img)
{
    int channels = 1, elem = 1;
    const char *dtype = "u1";
    switch (img->format) {
    case PixelFormat::Gray8:
        break;
    case PixelFormat::Gray16:
        elem = 2;
        dtype = "<u2";
        break;
    case PixelFormat::Rgb8:
    case PixelFormat::Bgr8:
        channels = 3;
        break;
    case PixelFormat::Rgba8:
        channels = 4;
        break;
    case PixelFormat::F32:
        elem = 4;
        dtype = "<f4";
        break;
    }
    const auto w = static_cast<py::ssize_t>(img->width), h = static_cast<py::ssize_t>(img->height);
    const auto stride = static_cast<py::ssize_t>(img->stride);
    const std::uint8_t *data = img->data ? img->data->data() : nullptr;
    const std::size_t have = img->data ? img->data->size() : 0;
    const std::size_t need =
        h ? static_cast<std::size_t>((h - 1) * stride + w * channels * elem) : 0;
    if (!sdk().numpy || have < need) {
        std::string bytes;
        for (py::ssize_t y = 0; y < h && data; ++y)
            if (static_cast<std::size_t>(y * stride + w * channels * elem) <= have)
                bytes.append(reinterpret_cast<const char *>(data + y * stride),
                             static_cast<std::size_t>(w * channels * elem));
        return py::bytes(bytes);
    }
    if (channels == 1)
        return borrowed_array(dtype, {h, w}, {stride, elem}, data, img);
    return borrowed_array(dtype, {h, w, channels}, {stride, channels * elem, elem}, data, img);
}

std::string type_name(const py::handle &o)
{
    return py::str(py::type::of(o).attr("__name__")).cast<std::string>();
}

std::expected<Value, std::string> ndarray_to_value(const py::handle &o)
{
    const int ndim = o.attr("ndim").cast<int>();
    const py::object dtype = o.attr("dtype");
    const std::string kind = dtype.attr("kind").cast<std::string>();
    const int itemsize = dtype.attr("itemsize").cast<int>();
    const auto contiguous = [&o](const char *dt) {
        return py::array(sdk().numpy->attr("ascontiguousarray")(o.attr("astype")(dt)));
    };
    if (ndim == 1) {
        if (kind == "b") {
            const py::array a = contiguous("?");
            const auto *p = static_cast<const std::uint8_t *>(a.data());
            std::vector<std::uint8_t> v(p, p + a.size());
            for (auto &b : v)
                b = b ? 1 : 0;
            return Value::array(Array::boolean(std::move(v)));
        }
        if (kind == "u" && itemsize == 1) {
            const py::array a = contiguous("u1");
            const auto *p = static_cast<const std::uint8_t *>(a.data());
            return Value::array(Array::u8(std::vector<std::uint8_t>(p, p + a.size())));
        }
        if (kind == "i" || kind == "u") {
            const py::array a = contiguous("<i8");
            const auto *p = static_cast<const std::int64_t *>(a.data());
            return Value::array(Array::i64(std::vector<std::int64_t>(p, p + a.size())));
        }
        if (kind == "f" && itemsize == 4) { // 07 §1.4: 4-byte floats stay F32
            const py::array a = contiguous("<f4");
            const auto *p = static_cast<const float *>(a.data());
            return Value::array(Array::f32(std::vector<float>(p, p + a.size())));
        }
        const py::array a = contiguous("<f8");
        const auto *p = static_cast<const double *>(a.data());
        return Value::array(Array::f64(std::vector<double>(p, p + a.size())));
    }
    if ((ndim == 2 || ndim == 3) && kind == "u" && itemsize == 1) {
        const py::tuple shape = o.attr("shape");
        const std::size_t channels = ndim == 3 ? shape[2].cast<std::size_t>() : 1;
        PixelFormat format;
        switch (channels) {
        case 1:
            format = PixelFormat::Gray8;
            break;
        case 3:
            format = PixelFormat::Bgr8;
            break; // OpenCV order
        case 4:
            format = PixelFormat::Rgba8;
            break;
        default:
            return std::unexpected("images with " + std::to_string(channels) +
                                   " channels are not supported");
        }
        const py::array a = contiguous("u1");
        const auto *p = static_cast<const std::uint8_t *>(a.data());
        Image img;
        img.height = shape[0].cast<std::uint32_t>();
        img.width = shape[1].cast<std::uint32_t>();
        img.stride = static_cast<std::uint32_t>(img.width * channels);
        img.format = format;
        img.timestamp = Timestamp::now();
        img.data = std::make_shared<const std::vector<std::uint8_t>>(p, p + a.size());
        return Value::image(std::move(img));
    }
    return std::unexpected("numpy arrays with ndim=" + std::to_string(ndim) + ", dtype kind '" +
                           kind + "' are not supported");
}

std::expected<Value, std::string> list_of(const py::iterable &items)
{
    std::vector<Value> out;
    for (const py::handle x : items) {
        auto v = from_py(x);
        if (!v)
            return std::unexpected(v.error());
        out.push_back(v->value_or(Value::bang()));
    }
    return Value::list(std::move(out));
}

} // namespace

py::object to_py(const Value &v)
{
    const Sdk &s = sdk();
    return std::visit(
        [&s](const auto &x) -> py::object {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, Bang>)
                return s.bang;
            else if constexpr (std::is_same_v<T, bool>)
                return py::bool_(x);
            else if constexpr (std::is_same_v<T, std::int64_t>)
                return py::int_(x);
            else if constexpr (std::is_same_v<T, double>)
                return py::float_(x);
            else if constexpr (std::is_same_v<T, Quantity>)
                return s.quantity(x.value, std::string(x.unit.view()));
            else if constexpr (std::is_same_v<T, Symbol>)
                return py::str(std::string(x.view()));
            else if constexpr (std::is_same_v<T, StringPtr>)
                return py::str(x ? *x : std::string());
            else if constexpr (std::is_same_v<T, ListPtr>) {
                py::list l;
                if (x)
                    for (const Value &item : *x)
                        l.append(to_py(item));
                return l;
            } else if constexpr (std::is_same_v<T, DictPtr>) {
                py::dict d;
                if (x)
                    for (const auto &[k, item] : *x)
                        d[py::str(std::string(k.view()))] = to_py(item);
                return d;
            } else if constexpr (std::is_same_v<T, Array>)
                return array_to_py(x);
            else if constexpr (std::is_same_v<T, WaveformPtr>) {
                py::object unit = x->unit ? py::object(py::str(std::string(x->unit->view())))
                                          : py::object(py::none());
                return s.waveform(array_to_py(x->samples), x->dt, x->t0.ns_since_epoch, unit);
            } else if constexpr (std::is_same_v<T, ImagePtr>)
                return image_to_py(x);
            else if constexpr (std::is_same_v<T, BytesPtr>)
                return py::bytes(x ? std::string(x->begin(), x->end()) : std::string());
            else if constexpr (std::is_same_v<T, DigitalPtr>)
                return py::bytes(x && x->data ? std::string(x->data->begin(), x->data->end())
                                              : std::string());
            else if constexpr (std::is_same_v<T, Timestamp>)
                return py::int_(x.ns_since_epoch);
            else // ErrorPtr
                return py::str(x ? x->message : std::string());
        },
        v.variant());
}

std::expected<std::optional<Value>, std::string> from_py(const py::handle &o)
{
    const Sdk &s = sdk();
    if (o.is_none())
        return std::nullopt;
    if (o.is(s.bang))
        return Value::bang();
    if (py::isinstance<py::bool_>(o))
        return Value::from(o.cast<bool>());
    if (py::isinstance<py::int_>(o)) {
        int overflow = 0;
        const long long i = PyLong_AsLongLongAndOverflow(o.ptr(), &overflow);
        if (!overflow)
            return Value::from(static_cast<std::int64_t>(i));
        return Value::from(PyLong_AsDouble(o.ptr()));
    }
    if (py::isinstance<py::float_>(o))
        return Value::from(o.cast<double>());
    if (py::isinstance<py::str>(o))
        return Value::symbol(o.cast<std::string>()); // never String (07 §1.4)
    if (py::isinstance<py::bytes>(o)) {
        const std::string b = o.cast<std::string>();
        return Value::bytes(std::vector<std::uint8_t>(b.begin(), b.end()));
    }
    if (py::isinstance(o, s.quantity))
        return Value::quantity(o.attr("value").cast<double>(),
                               Symbol::intern(o.attr("unit").cast<std::string>()));
    if (py::isinstance(o, s.waveform)) {
        auto samples = from_py(o.attr("samples"));
        if (!samples)
            return std::unexpected(samples.error());
        std::optional<Array> arr;
        if (*samples) {
            if (const Array *a = (*samples)->get_if<Array>())
                arr = *a;
            else if (const ListPtr *l = (*samples)->get_if<ListPtr>(); l && *l) {
                std::vector<double> xs;
                for (const Value &x : **l)
                    xs.push_back(x.as_f64().value_or(std::nan("")));
                arr = Array::f64(std::move(xs));
            }
        }
        if (!arr)
            return std::unexpected("Waveform.samples must be an array or a list of numbers");
        const py::object unit = o.attr("unit");
        std::optional<Unit> u;
        if (!unit.is_none())
            u = Symbol::intern(unit.cast<std::string>());
        return Value::waveform(Waveform{.t0 = Timestamp{o.attr("t0").cast<std::int64_t>()},
                                        .dt = o.attr("dt").cast<double>(),
                                        .unit = u,
                                        .samples = std::move(*arr)});
    }
    if (py::isinstance(o, s.array)) { // hydridae.Array: out as an array of its kind
        const std::string kind = o.attr("kind").cast<std::string>();
        const auto n = static_cast<std::size_t>(py::len(o));
        std::vector<double> f;
        f.reserve(n);
        for (const py::handle x : o) {
            if (!(py::isinstance<py::int_>(x) || py::isinstance<py::float_>(x) ||
                  py::isinstance<py::bool_>(x)))
                return std::unexpected("an Array holds numbers, not " + type_name(x));
            f.push_back(PyFloat_AsDouble(x.ptr()));
        }
        if (kind == "f32")
            return Value::array(Array::f32(std::vector<float>(f.begin(), f.end())));
        if (kind == "i64" || kind == "u8" || kind == "bool") {
            std::vector<std::int64_t> i;
            for (const double x : f)
                i.push_back(static_cast<std::int64_t>(x));
            if (kind == "i64")
                return Value::array(Array::i64(std::move(i)));
            std::vector<std::uint8_t> b;
            for (const std::int64_t x : i)
                b.push_back(static_cast<std::uint8_t>(kind == "bool" ? x != 0 : x));
            return Value::array(kind == "u8" ? Array::u8(std::move(b))
                                             : Array::boolean(std::move(b)));
        }
        return Value::array(Array::f64(std::move(f)));
    }
    if (s.numpy) {
        if (py::isinstance(o, s.numpy->attr("ndarray"))) {
            auto v = ndarray_to_value(o);
            if (!v)
                return std::unexpected(v.error());
            return std::optional(std::move(*v));
        }
        if (py::isinstance(o, s.numpy->attr("generic")))
            return from_py(o.attr("item")());
    }
    if (py::isinstance<py::list>(o) || py::isinstance<py::tuple>(o)) {
        auto l = list_of(py::reinterpret_borrow<py::iterable>(o));
        if (!l)
            return std::unexpected(l.error());
        return std::optional(std::move(*l));
    }
    if (py::isinstance<py::dict>(o)) {
        std::map<Symbol, Value> m;
        for (const auto &[k, x] : py::reinterpret_borrow<py::dict>(o)) {
            auto v = from_py(x);
            if (!v)
                return std::unexpected(v.error());
            m.insert_or_assign(Symbol::intern(py::str(k).cast<std::string>()),
                               v->value_or(Value::bang()));
        }
        return Value::dict(std::move(m));
    }
    return std::unexpected("cannot convert Python " + type_name(o) + " to a value");
}

} // namespace hy::python
