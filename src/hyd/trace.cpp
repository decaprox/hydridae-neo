#include "trace.hpp"

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "hy/core/patch.hpp"
#include "hy/core/text.hpp"

namespace fs = std::filesystem;

namespace hy::hyd {
namespace {

std::string node_label(NodeId id)
{
    return "#" + std::to_string(id.v);
}

std::string os_error(int err)
{
    return std::string(std::strerror(err)) + " (os error " + std::to_string(err) + ")";
}

/// Writes what it receives to the engine log; the tracer turns those lines into `probe` lines.
class TraceProbe final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value v) override { ctx.post(to_string(v)); }
};

template <class T>
std::optional<T> parse_number(std::string_view s)
{
    T v{};
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size())
        return std::nullopt;
    return v;
}

/// The first word of `s` and the rest (leading blanks removed).
std::optional<std::pair<std::string_view, std::string_view>> word(std::string_view s)
{
    const auto is_blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && is_blank(s.front()))
        s.remove_prefix(1);
    if (s.empty())
        return std::nullopt;
    std::size_t end = 0;
    while (end < s.size() && !is_blank(s[end]))
        ++end;
    std::string_view rest = s.substr(end);
    while (!rest.empty() && is_blank(rest.front()))
        rest.remove_prefix(1);
    return std::pair{s.substr(0, end), rest};
}

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

/// Milliseconds as logical time (nanoseconds); null for negative or non-finite values.
std::optional<Time> time_of(double ms)
{
    if (!std::isfinite(ms) || ms < 0.0)
        return std::nullopt;
    return Time{static_cast<std::uint64_t>(std::llround(ms * 1e6))};
}

std::expected<Time, std::string> parse_time(std::string_view text)
{
    std::string_view t = text;
    if (t.starts_with('+'))
        t.remove_prefix(1);
    const auto v = parse_number<double>(t);
    if (const auto at = v ? time_of(*v) : std::nullopt)
        return *at;
    return std::unexpected("`" + std::string(text) + "` is not a time");
}

std::expected<NodeId, std::string> parse_node(std::string_view text)
{
    std::string_view digits = text;
    if (digits.starts_with('#'))
        digits.remove_prefix(1);
    if (const auto v = parse_number<std::uint32_t>(digits))
        return NodeId{*v};
    return std::unexpected("`" + std::string(text) + "` is not a node id");
}

std::expected<Step, std::string> parse_step(std::string_view line)
{
    const auto first = word(line);
    if (!first)
        return std::unexpected("empty line");
    auto at = parse_time(first->first);
    if (!at)
        return std::unexpected(at.error());
    const auto second = word(first->second);
    if (!second)
        return std::unexpected("a command is expected after the time");
    const std::string_view cmd = second->first;
    std::string_view rest = second->second;
    const auto missing = [&cmd](std::string_view what) {
        return std::unexpected("`" + std::string(cmd) + "`: " + std::string(what) + " expected");
    };
    Step step;
    step.at = *at;
    Action &a = step.action;
    if (cmd == "send") {
        const auto n = word(rest);
        if (!n)
            return missing("a node");
        const auto inlet = word(n->second);
        if (!inlet)
            return missing("an inlet");
        auto node = parse_node(n->first);
        if (!node)
            return std::unexpected(node.error());
        const auto port = parse_number<std::uint16_t>(inlet->first);
        if (!port)
            return std::unexpected("`" + std::string(inlet->first) + "` is not an inlet number");
        auto value = parse_script_value(inlet->second);
        if (!value)
            return std::unexpected(value.error());
        a.kind = Action::Kind::Send;
        a.node = *node;
        a.inlet = *port;
        a.value = std::move(*value);
    } else if (cmd == "ui") {
        const auto n = word(rest);
        if (!n)
            return missing("a node");
        auto node = parse_node(n->first);
        if (!node)
            return std::unexpected(node.error());
        auto value = parse_script_value(n->second);
        if (!value)
            return std::unexpected(value.error());
        a.kind = Action::Kind::Ui;
        a.node = *node;
        a.value = std::move(*value);
    } else if (cmd == "attr") {
        const auto n = word(rest);
        if (!n)
            return missing("a node");
        const auto name = word(n->second);
        if (!name)
            return missing("an attribute name");
        auto node = parse_node(n->first);
        if (!node)
            return std::unexpected(node.error());
        auto value = parse_script_value(name->second);
        if (!value)
            return std::unexpected(value.error());
        a.kind = Action::Kind::Attr;
        a.node = *node;
        a.name = std::string(name->first);
        a.value = std::move(*value);
    } else if (cmd == "load") {
        if (rest.empty())
            return missing("a path");
        a.kind = Action::Kind::Load;
        a.path = fs::path(std::string(rest));
    } else {
        return std::unexpected("unknown command `" + std::string(cmd) + "` (send, ui, attr, load)");
    }
    return step;
}

std::string escape(std::string_view s)
{
    std::string out;
    for (const char c : s) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += c;
        }
    }
    return out;
}

class Tracer
{
public:
    Tracer(Engine &engine, std::vector<ProbeSpec> specs)
        : engine_(engine)
        , specs_(std::move(specs))
    {}

    std::string out;

    /// Loads `patch` (with the probes added) and reports what went wrong.
    void load(Patch patch)
    {
        std::vector<std::string> problems = add_probes(patch);
        for (std::string &p : engine_.load(std::move(patch)).problems)
            problems.push_back(std::move(p));
        for (const std::string &p : problems)
            problem(p);
        flush();
    }

    void apply(const Action &a)
    {
        switch (a.kind) {
        case Action::Kind::Send: {
            const Ports *p = engine_.ports(a.node);
            if (!p)
                problem("send: no node " + node_label(a.node));
            else if (a.inlet >= p->inlets.size())
                problem("send: node " + node_label(a.node) + " has no inlet " +
                        std::to_string(a.inlet));
            else
                engine_.send(PortRef{a.node, a.inlet}, a.value);
            break;
        }
        case Action::Kind::Ui:
            if (engine_.widget(a.node))
                engine_.ui_input(a.node, a.value);
            else
                problem("ui: " + node_label(a.node) + " is not a widget");
            break;
        case Action::Kind::Attr: {
            auto dropped = engine_.set_attr(a.node, a.name, a.value);
            if (!dropped) {
                problem("attr: " + dropped.error().message);
                break;
            }
            for (const Connection &c : *dropped)
                problem("dropped connection " + node_label(c.from.node) + ":" +
                        std::to_string(c.from.port) + " \xe2\x86\x92 " + node_label(c.to.node) +
                        ":" + std::to_string(c.to.port) + " (no such port)");
            break;
        }
        case Action::Kind::Load: {
            auto p = read_patch_file(a.path);
            if (p)
                load(std::move(*p));
            else
                problem("load: " + p.error());
            break;
        }
        }
        flush();
    }

    /// Writes the events the engine has collected, stamped with the current logical time.
    void flush()
    {
        for (EngineEvent &e : engine_.drain_events()) {
            switch (e.kind) {
            case EngineEvent::Kind::Log:
                if (e.node && probes_.contains(*e.node))
                    line("probe", probes_[*e.node], e.text);
                else
                    line("log", e.node ? node_label(*e.node) : "-", e.text);
                break;
            case EngineEvent::Kind::NodeError:
                line("error", node_label(*e.node), e.text);
                break;
            case EngineEvent::Kind::NodeOk:
                line("ok", node_label(*e.node), "");
                break;
            case EngineEvent::Kind::NodeStatus:
                line("status", node_label(*e.node), e.status.value_or(""));
                break;
            }
        }
    }

    void problem(std::string_view text) { line("problem", "-", text); }

private:
    void line(std::string_view kind, std::string_view who, std::string_view text)
    {
        char t[64];
        std::snprintf(t, sizeof t, "%.3f", engine_.now().as_millis_f64());
        out += t;
        out += '\t';
        out += kind;
        out += '\t';
        out += who;
        out += '\t';
        out += escape(text);
        out += '\n';
    }

    /// Adds a probe node to `patch` for every spec; a probe of a node that does not exist is
    /// skipped.
    std::vector<std::string> add_probes(Patch &patch)
    {
        probes_.clear();
        std::vector<std::string> problems;
        for (const ProbeSpec &spec : specs_) {
            const std::string label =
                std::to_string(spec.node.v) + ":" + std::to_string(spec.outlet);
            if (!patch.graph.node(spec.node)) {
                problems.push_back("probe " + label + ": no node " + node_label(spec.node));
                continue;
            }
            const NodeId id = patch.graph.add_node(NodeDef(probe_type, {Value::symbol(label)}));
            if (auto r = patch.graph.connect(PortRef{spec.node, spec.outlet}, PortRef{id, 0}); r) {
                probes_.emplace(id, label);
            } else {
                (void)patch.graph.remove_node(id);
                problems.push_back("probe " + label + ": " + r.error().message());
            }
        }
        return problems;
    }

    Engine &engine_;
    std::vector<ProbeSpec> specs_;
    std::map<NodeId, std::string> probes_;
};

} // namespace

std::expected<ProbeSpec, std::string> ProbeSpec::parse(std::string_view s)
{
    const auto bad = [&s] {
        return std::unexpected("`" + std::string(s) + "` is not NODE:OUTLET");
    };
    const std::size_t colon = s.find(':');
    if (colon == std::string_view::npos)
        return bad();
    const auto n = parse_number<std::uint32_t>(trim(s.substr(0, colon)));
    const auto o = parse_number<std::uint16_t>(trim(s.substr(colon + 1)));
    if (!n || !o)
        return bad();
    return ProbeSpec{NodeId{*n}, *o};
}

void register_probe(Registry &r)
{
    r.add(NodeDoc(std::string(probe_type), "internal", "Records values for `hyd trace`.")
              .with_args("<label>"),
          [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
              return Instance::make<TraceProbe>(Ports().hot("in", PortType::Any, ""))
                  .with_policy(Policy::Any);
          });
}

std::expected<Value, std::string> parse_script_value(std::string_view text)
{
    auto b = parse_box("v " + std::string(text));
    if (!b)
        return std::unexpected(b.error().message());
    if (!b->attrs.empty())
        return std::unexpected("`@` attributes are not values");
    switch (b->args.size()) {
    case 0:
        return Value::bang();
    case 1: {
        if (const Symbol *s = b->args[0].get_if<Symbol>(); s && s->view() == "bang")
            return Value::bang();
        return std::move(b->args[0]);
    }
    default:
        return Value::list(std::move(b->args));
    }
}

std::expected<std::vector<Step>, std::string> parse_script(std::string_view text,
                                                           std::string_view file)
{
    std::vector<Step> steps;
    std::size_t line_no = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t nl = text.find('\n', pos);
        std::string_view raw = text.substr(pos, nl == std::string_view::npos ? nl : nl - pos);
        pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
        ++line_no;
        if (nl == std::string_view::npos && raw.empty())
            break;
        std::string_view code = raw.substr(0, raw.find('#'));
        std::string_view line = trim(code);
        // a `#` inside a quoted string is not a comment: take the whole line then
        if (std::ranges::count(line, '"') % 2 == 1)
            line = trim(raw);
        if (line.empty())
            continue;
        auto step = parse_step(line);
        if (!step)
            return std::unexpected(std::string(file) + ":" + std::to_string(line_no) + ": " +
                                   step.error());
        steps.push_back(std::move(*step));
    }
    std::ranges::stable_sort(steps, [](const Step &a, const Step &b) { return a.at < b.at; });
    return steps;
}

std::expected<Patch, std::string> read_patch_file(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::unexpected(path.string() + ": " + os_error(errno ? errno : ENOENT));
    std::ostringstream ss;
    ss << in.rdbuf();
    auto p = Patch::from_json_str(ss.str());
    if (!p)
        return std::unexpected(path.string() + ": " + p.error().message);
    return std::move(*p);
}

std::expected<std::string, std::string>
trace(Registry registry, Patch patch, const std::vector<Step> &steps, const TraceOptions &opts)
{
    const auto end = time_of(opts.until_ms);
    if (!end)
        return std::unexpected("--until " + std::to_string(opts.until_ms) + " is not a time");
    Engine engine(std::move(registry), ClockMode::Virtual);
    engine.set_wall_base(Timestamp{opts.wall_base});
    Tracer tr(engine, opts.probes);
    tr.load(std::move(patch));

    std::size_t next_step = 0;
    std::uint64_t guard = 0;
    for (;;) {
        std::optional<Time> next;
        if (next_step < steps.size())
            next = steps[next_step].at;
        if (const auto timer = engine.next_event_time(); timer && (!next || *timer < *next))
            next = timer;
        if (!next || *next > *end)
            break;
        if (++guard > opts.max_steps)
            return std::unexpected("the trace does not settle at " + to_string(*next));
        engine.run_until(*next);
        tr.flush();
        while (next_step < steps.size() && steps[next_step].at <= *next)
            tr.apply(steps[next_step++].action);
    }
    engine.run_until(*end);
    tr.flush();

    const Metrics &m = engine.metrics();
    tr.out += "# metrics cascades=" + std::to_string(m.cascades) +
              " deliveries=" + std::to_string(m.deliveries) +
              " aborted=" + std::to_string(m.aborted_cascades) +
              " max_stack=" + std::to_string(m.max_stack) + "\n";
    return std::move(tr.out);
}

std::expected<std::string, std::string> run_trace(Registry registry, const fs::path &patch,
                                                  const TraceOptions &opts)
{
    register_probe(registry);
    std::vector<Step> steps;
    if (opts.script) {
        std::ifstream in(*opts.script, std::ios::binary);
        if (!in)
            return std::unexpected(opts.script->string() + ": " + os_error(errno ? errno : ENOENT));
        std::ostringstream ss;
        ss << in.rdbuf();
        auto s = parse_script(ss.str(), opts.script->string());
        if (!s)
            return std::unexpected(s.error());
        steps = std::move(*s);
    }
    auto p = read_patch_file(patch);
    if (!p)
        return std::unexpected(p.error());
    return trace(std::move(registry), std::move(*p), steps, opts);
}

} // namespace hy::hyd
