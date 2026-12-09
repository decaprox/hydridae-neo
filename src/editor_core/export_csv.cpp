#include "hy/editor_core/export_csv.hpp"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <vector>

namespace hy::editor {

namespace {

std::vector<double> numbers(const Value &v)
{
    std::vector<double> out;
    if (const auto *a = v.get_if<Array>()) {
        for (std::size_t i = 0; i < a->size(); ++i)
            if (const auto x = a->get_f64(i))
                out.push_back(*x);
    } else if (const auto *l = v.get_if<ListPtr>(); l && *l) {
        for (const Value &x : **l)
            if (const auto f = x.as_f64())
                out.push_back(*f);
    }
    return out;
}

std::string number(double v)
{
    if (!std::isfinite(v))
        return {};
    char b[64];
    std::snprintf(b, sizeof b, "%.10g", v);
    return b;
}

std::string iso_local(std::int64_t ns)
{
    const std::time_t s = static_cast<std::time_t>(ns / 1'000'000'000);
    const int ms = static_cast<int>((ns / 1'000'000) % 1000);
    std::tm tm{};
    localtime_r(&s, &tm);
    char date[32], zone[8];
    std::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &tm);
    std::strftime(zone, sizeof zone, "%z", &tm); // +0400
    std::string z = zone;
    if (z.size() == 5)
        z.insert(3, ":"); // +04:00
    char out[64];
    std::snprintf(out, sizeof out, "%s.%03d%s", date, ms < 0 ? 0 : ms, z.c_str());
    return out;
}

} // namespace

std::string chart_csv(const Value &data, std::optional<std::int64_t> wall_base_ns)
{
    std::vector<std::pair<std::vector<double>, std::vector<double>>> series;
    if (const auto *l = data.get_if<ListPtr>(); l && *l)
        for (const Value &s : **l)
            if (const auto *p = s.get_if<ListPtr>(); p && *p && (*p)->size() == 2)
                series.emplace_back(numbers((**p)[0]), numbers((**p)[1]));
    std::string out;
    std::string head;
    for (std::size_t i = 0; i < series.size(); ++i)
        head += (i ? "," : "") + std::string("series ") + std::to_string(i);
    if (!wall_base_ns) { // the values alone, a column per series
        out = head + "\n";
        std::size_t rows = 0;
        for (const auto &s : series)
            rows = std::max(rows, s.second.size());
        for (std::size_t r = 0; r < rows; ++r) {
            for (std::size_t i = 0; i < series.size(); ++i) {
                if (i)
                    out += ',';
                // a series shorter than the others: 0 (owner, 2026-12-09), not an empty cell
                out += r < series[i].second.size() ? number(series[i].second[r]) : "0";
            }
            out += '\n';
        }
        return out;
    }
    // a row per moment: the series that have a sample then fill their cells
    std::map<double, std::vector<std::optional<double>>> rows;
    for (std::size_t i = 0; i < series.size(); ++i) {
        const auto &[t, v] = series[i];
        for (std::size_t k = 0; k < std::min(t.size(), v.size()); ++k) {
            auto &row = rows[t[k]];
            row.resize(series.size());
            row[i] = v[k];
        }
    }
    out = "timestamp,t" + (head.empty() ? std::string() : "," + head) + "\n";
    const double first = rows.empty() ? 0.0 : rows.begin()->first;
    for (auto &[t, cells] : rows) {
        cells.resize(series.size());
        out += iso_local(*wall_base_ns + static_cast<std::int64_t>(std::llround(t * 1e9)));
        out += ',' + number(t - first);
        for (const auto &c : cells)
            out += ',' + (c ? number(*c) : std::string("0")); // no sample then: 0
        out += '\n';
    }
    return out;
}

} // namespace hy::editor
