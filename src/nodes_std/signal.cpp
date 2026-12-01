#include "signal.hpp"

namespace hy::nodes_std {

std::optional<std::pair<std::vector<double>, std::optional<Meta>>> samples(const Value &v)
{
    if (const Array *a = v.get_if<Array>()) {
        std::vector<double> out;
        for (std::size_t i = 0; i < a->size(); ++i)
            if (const auto x = a->get_f64(i))
                out.push_back(*x);
        return std::pair{std::move(out), std::nullopt};
    }
    if (const auto *w = v.get_if<WaveformPtr>()) {
        std::vector<double> out;
        for (std::size_t i = 0; i < (*w)->samples.size(); ++i)
            if (const auto x = (*w)->samples.get_f64(i))
                out.push_back(*x);
        return std::pair{std::move(out), std::optional(Meta{(*w)->t0, (*w)->dt, (*w)->unit})};
    }
    if (const auto *l = v.get_if<ListPtr>(); l && !(*l)->empty()) {
        std::vector<double> out;
        for (const Value &e : **l) {
            const auto x = e.as_f64();
            if (!x)
                return std::nullopt;
            out.push_back(*x);
        }
        return std::pair{std::move(out), std::nullopt};
    }
    return std::nullopt;
}

std::optional<Data> Data::from_value(const Value &v)
{
    if (const auto x = v.as_f64())
        return of_scalar(*x);
    if (auto s = hy::nodes_std::samples(v))
        return of_samples(std::move(s->first), std::move(s->second));
    return std::nullopt;
}

Value Data::into_value() const
{
    return scalar ? Value::from(*scalar) : to_value(samples, meta);
}

Value to_value(std::vector<double> s, const std::optional<Meta> &meta)
{
    Array samples = Array::f64(std::move(s));
    if (!meta)
        return Value::array(std::move(samples));
    return Value::waveform(Waveform{meta->t0, meta->dt, meta->unit, std::move(samples)});
}

std::optional<Value> map_numeric(const Value &v, const std::function<double(double)> &f)
{
    const auto d = Data::from_value(v);
    if (!d)
        return std::nullopt;
    if (d->is_scalar())
        return Value::from(f(*d->scalar));
    std::vector<double> out;
    out.reserve(d->samples.size());
    for (const double x : d->samples)
        out.push_back(f(x));
    return to_value(std::move(out), d->meta);
}

std::expected<std::vector<Data>, std::string>
broadcast(std::span<const Data> ops,
          const std::function<std::vector<double>(std::span<const double>)> &f)
{
    std::optional<std::size_t> len;
    std::optional<Meta> meta;
    for (const Data &d : ops) {
        if (d.is_scalar())
            continue;
        if (!len)
            len = d.samples.size();
        else if (*len != d.samples.size())
            return std::unexpected("array lengths differ: " + std::to_string(*len) + " and " +
                                   std::to_string(d.samples.size()));
        if (!meta)
            meta = d.meta;
    }
    std::vector<double> args(ops.size(), 0.0);
    const auto fill = [&](std::size_t i) {
        for (std::size_t k = 0; k < ops.size(); ++k)
            args[k] = ops[k].is_scalar() ? *ops[k].scalar : ops[k].samples[i];
    };
    std::vector<Data> out;
    if (!len) {
        fill(0);
        for (const double x : f(args))
            out.push_back(Data::of_scalar(x));
        return out;
    }
    std::vector<std::vector<double>> cols;
    for (std::size_t i = 0; i < *len; ++i) {
        fill(i);
        const std::vector<double> r = f(args);
        if (cols.empty())
            cols.assign(r.size(), {});
        for (std::size_t k = 0; k < r.size(); ++k)
            cols[k].push_back(r[k]);
    }
    if (cols.empty()) {
        // zero-length arrays: run once on zeros to learn the number of outputs
        cols.assign(f(std::vector<double>(ops.size(), 0.0)).size(), {});
    }
    for (auto &c : cols)
        out.push_back(Data::of_samples(std::move(c), meta));
    return out;
}

} // namespace hy::nodes_std
