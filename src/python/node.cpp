// `py` and library nodes: calls into the SDK's `_invoke`, actions applied in order (07 §1.3).
// Synchronous calls run on the scheduler thread with the GIL; @async ones on the single worker
// thread `hy-python`, whose answer comes back through the NodeSender as a new cascade.
#include "hy/python/node.hpp"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "hy/engine/time.hpp"
#include "hy/python/conv.hpp"
#include "hy/python/watchdog.hpp"

namespace hy::python {

namespace {

struct Action
{
    enum class Kind { Emit, Post, Error, Schedule } kind;
    std::size_t outlet = 0;
    Value value;
    std::string text;
    double ms = 0;
    std::uint64_t token = 0;
};

/// The result of one call.
struct Outcome
{
    bool ok = false;
    std::optional<Value> ret;
    std::vector<Action> actions;
    std::string line, full; // when !ok
};

Outcome failed(std::string msg)
{
    Outcome o;
    o.line = msg;
    o.full = std::move(msg);
    return o;
}

/// Under the GIL.
Outcome call(const py::object &obj, const char *method,
             const std::vector<std::optional<Value>> &args, std::size_t inlet, double now_s,
             bool watched = false)
{
    std::optional<detail::Watch> watch;
    try {
        py::tuple t(args.size());
        for (std::size_t i = 0; i < args.size(); ++i)
            t[i] = args[i] ? to_py(*args[i]) : py::object(py::none());
        if (watched)
            watch.emplace();
        const py::tuple r = invoke(obj, method, t, static_cast<std::int64_t>(inlet), now_s);
        if (watch)
            watch->disarm();
        Outcome out;
        auto ret = from_py(r[0]);
        if (!ret)
            return failed("return value: " + ret.error());
        out.ret = std::move(*ret);
        for (const py::handle a : py::reinterpret_borrow<py::list>(r[1])) {
            const py::tuple at = py::reinterpret_borrow<py::tuple>(a);
            const std::string kind = at[0].cast<std::string>();
            if (kind == "emit") {
                auto v = from_py(at[2]);
                if (!v)
                    return failed("emit: " + v.error());
                if (*v)
                    out.actions.push_back(
                        {Action::Kind::Emit, at[1].cast<std::size_t>(), std::move(**v), {}, 0, 0});
            } else if (kind == "post") {
                out.actions.push_back({Action::Kind::Post, 0, {}, at[1].cast<std::string>(), 0, 0});
            } else if (kind == "error") {
                out.actions.push_back(
                    {Action::Kind::Error, 0, {}, at[1].cast<std::string>(), 0, 0});
            } else if (kind == "schedule") {
                out.actions.push_back({Action::Kind::Schedule,
                                       0,
                                       {},
                                       {},
                                       at[1].cast<double>(),
                                       at[2].cast<std::uint64_t>()});
            }
        }
        out.ok = true;
        return out;
    } catch (py::error_already_set &e) {
        const bool timed_out = watch && (watch->disarm(), e.matches(sdk().timeout));
        auto [line, full] = describe(e);
        Outcome o;
        o.line = timed_out
                     ? "python call exceeded " + std::to_string(call_timeout().count()) + " ms"
                     : std::move(line);
        o.full = std::move(full);
        return o;
    } catch (const std::exception &e) { // a cast that did not fit
        return failed(std::string("python: ") + e.what());
    }
}

// ------------------------------------------------------------------------------------- worker

struct Job
{
    PyRef obj;
    const char *method;
    std::vector<std::optional<Value>> args;
    std::size_t inlet;
    double now_s;
    NodeSender reply;
};

struct Reply
{
    Outcome out;
};

/// The single `hy-python` thread; stopped by stop_worker() (T6).
class Worker
{
public:
    static Worker &get()
    {
        std::call_once(once_, [] { instance_ = new Worker; }); // never destroyed: stop() ends it
        return *instance_;
    }
    /// Null when nothing ever used the worker.
    static Worker *existing() { return instance_.load(); }
    /// False when stopped.
    bool push(Job j)
    {
        {
            std::lock_guard l(m_);
            if (stopped_)
                return false;
            jobs_.push_back(std::move(j));
        }
        cv_.notify_one();
        return true;
    }
    void stop()
    {
        std::deque<Job> dropped;
        {
            std::lock_guard l(m_);
            if (stopped_)
                return;
            stopped_ = true;
            dropped.swap(jobs_);
        }
        cv_.notify_all();
        if (thread_.joinable())
            thread_.join();
        // `dropped` holds Python objects: their deleters take the GIL
    }

private:
    Worker()
        : thread_([this] { run(); })
    {}
    void run()
    {
        while (true) {
            Job j;
            {
                std::unique_lock l(m_);
                cv_.wait(l, [this] { return stopped_ || !jobs_.empty(); });
                if (stopped_)
                    return;
                j = std::move(jobs_.front());
                jobs_.pop_front();
            }
            Outcome out;
            {
                py::gil_scoped_acquire gil;
                out = call(*j.obj, j.method, j.args, j.inlet, j.now_s);
            }
            j.reply.send_value(Reply{std::move(out)});
            j.obj.reset(); // the deleter takes the GIL itself
        }
    }
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    bool stopped_ = false;
    std::thread thread_;
    static inline std::once_flag once_;
    static inline std::atomic<Worker *> instance_{nullptr};
};

// --------------------------------------------------------------------------------------- node

class PyNode final : public Node
{
public:
    PyNode(PyRef obj, std::size_t n_in, std::size_t n_out, std::size_t required, bool async)
        : obj_(std::move(obj))
        , n_in_(n_in)
        , n_out_(n_out)
        , required_(required)
        , async_(async)
    {}

    void on_start(Ctx &ctx) override { run(ctx, "setup", {}, 0); }

    void fire(Ctx &ctx, std::size_t inlet) override
    {
        std::vector<std::optional<Value>> args;
        for (std::size_t i = 0; i < n_in_; ++i) {
            const Value *v = ctx.input(i);
            args.push_back(v ? std::optional(*v) : std::nullopt);
        }
        while (args.size() > required_ && !args.back())
            args.pop_back();
        run(ctx, "fire", std::move(args), inlet);
    }

    void on_timer(Ctx &ctx, std::uint64_t token) override
    {
        const auto t = static_cast<std::int64_t>(std::min<std::uint64_t>(token, INT64_MAX));
        run(ctx, "on_timer", {Value::from(t)}, 0);
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Reply *r = payload_cast<Reply>(msg))
            apply(ctx, r->out);
    }

    bool on_attr(Ctx &, std::string_view name, const Value &) override
    {
        return name == "size" || name == "label";
    }

private:
    void run(Ctx &ctx, const char *method, std::vector<std::optional<Value>> args,
             std::size_t inlet)
    {
        const double now_s = ctx.now().as_millis_f64() / 1000.0;
        if (async_) {
            if (!Worker::get().push(Job{obj_, method, std::move(args), inlet, now_s, ctx.sender()}))
                ctx.error("python worker is gone");
            return;
        }
        Outcome out;
        {
            py::gil_scoped_acquire gil;
            out = call(*obj_, method, args, inlet, now_s, true);
        }
        apply(ctx, out);
    }

    void apply(Ctx &ctx, const Outcome &out)
    {
        if (!out.ok) {
            ctx.error(out.line);
            ctx.post(out.full);
            return;
        }
        bool had_error = false;
        for (const Action &a : out.actions) {
            switch (a.kind) {
            case Action::Kind::Emit:
                if (a.outlet < n_out_) {
                    ctx.emit(a.outlet, a.value);
                } else {
                    had_error = true;
                    ctx.error("emit to outlet " + std::to_string(a.outlet) + ", but the node has " +
                              std::to_string(n_out_) + " (set @out)");
                }
                break;
            case Action::Kind::Post:
                ctx.post(a.text);
                break;
            case Action::Kind::Error:
                had_error = true;
                ctx.error(a.text);
                break;
            case Action::Kind::Schedule:
                ctx.schedule_in(millis(a.ms), a.token);
                break;
            }
        }
        if (out.ret && n_out_ > 0)
            ctx.emit(0, *out.ret);
        if (!had_error)
            ctx.clear_error();
    }

    PyRef obj_;
    std::size_t n_in_, n_out_, required_;
    bool async_;
};

Ports ports_of(const std::vector<std::pair<std::string, bool>> &inlets,
               const std::vector<std::string> &outlets)
{
    Ports p;
    for (const auto &[name, hot] : inlets)
        p.inlets.push_back(
            PortSpec{name, PortType::Any, hot,
                     hot ? "argument of `fire`, makes it run" : "argument of `fire`, stored"});
    for (const std::string &name : outlets)
        p.outlets.push_back(
            PortSpec{name, PortType::Any, false, "what `fire` returns or `emit` sends"});
    return p;
}

/// args and attrs (without `code`) for Python; under the GIL.
std::pair<py::list, py::dict> py_args_attrs(std::span<const Value> args, const Attrs &attrs)
{
    py::list a;
    for (const Value &v : args)
        a.append(to_py(v));
    py::dict d;
    for (const auto &[k, v] : attrs)
        if (k != "code")
            d[py::str(k)] = to_py(v);
    return {a, d};
}

std::string text_of(const Value &v)
{
    if (const StringPtr *s = v.get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(v);
}

constexpr const char *default_code = "def fire(x):\n    return x\n";

std::expected<Instance, std::string> create_inline_node(std::span<const Value> args,
                                                        const Attrs &attrs)
{
    if (auto ok = init(); !ok)
        return std::unexpected(ok.error());
    const std::string code = code_of(attrs);
    // the first argument, a word, is the node's name: `name` in its code and `<py name>` in its
    // tracebacks; a patch with a number first (or none) has no name and keeps all its args
    std::string name;
    if (!args.empty() && (args[0].get_if<Symbol>() || args[0].get_if<StringPtr>())) {
        name = text_of(args[0]);
        args = args.subspan(1);
    }
    std::size_t n_out = 1;
    if (const auto o = attrs.find("out"); o != attrs.end() && o->second.is_number())
        n_out = static_cast<std::size_t>(std::clamp<std::int64_t>(o->second.to_i64_lossy(), 0, 32));
    const auto as = attrs.find("async");
    const bool async = as != attrs.end() && as->second.is_truthy();
    py::gil_scoped_acquire gil;
    try {
        auto [a, d] = py_args_attrs(args, attrs);
        const py::tuple r = create_inline(code, a, d, name);
        std::vector<std::pair<std::string, bool>> inlets;
        for (const py::handle i : py::reinterpret_borrow<py::list>(r[1])) {
            const py::tuple t = py::reinterpret_borrow<py::tuple>(i);
            inlets.emplace_back(t[0].cast<std::string>(), t[1].cast<bool>());
        }
        std::vector<std::string> outlets;
        for (std::size_t i = 0; i < n_out; ++i)
            outlets.push_back(std::to_string(i));
        const auto required = r[2].cast<std::size_t>();
        Ports p = ports_of(inlets, outlets);
        return Instance::make<PyNode>(std::move(p), hold(r[0]), inlets.size(), n_out, required,
                                      async);
    } catch (py::error_already_set &e) {
        return std::unexpected(describe(e).first);
    } catch (const std::exception &e) {
        return std::unexpected(std::string("python: ") + e.what());
    }
}

} // namespace

PyRef hold(py::object o)
{
    return PyRef(new py::object(std::move(o)), [](py::object *p) {
        py::gil_scoped_acquire gil;
        delete p;
    });
}

std::string code_of(const Attrs &attrs)
{
    const auto c = attrs.find("code");
    if (c == attrs.end())
        return default_code;
    if (const ListPtr *l = c->second.get_if<ListPtr>()) {
        std::string out;
        if (*l)
            for (std::size_t i = 0; i < (*l)->size(); ++i) {
                if (i)
                    out += '\n';
                out += text_of((**l)[i]);
            }
        return out;
    }
    if (c->second.get_if<StringPtr>() || c->second.get_if<Symbol>())
        return text_of(c->second);
    return default_code;
}

std::expected<Instance, std::string>
create_class_node(const PyRef &cls, std::span<const Value> args, const Attrs &attrs)
{
    py::gil_scoped_acquire gil;
    try {
        const py::object meta = cls->attr("_hy_meta");
        const auto as = attrs.find("async");
        bool async = as != attrs.end() && as->second.is_truthy();
        if (!async && meta.contains("asynchronous"))
            async = meta["asynchronous"].cast<bool>();
        std::optional<std::string> policy;
        if (meta.contains("policy") && !meta["policy"].is_none())
            policy = meta["policy"].cast<std::string>();
        auto [a, d] = py_args_attrs(args, attrs);
        const py::tuple r = create_class(*cls, a, d);
        std::vector<std::pair<std::string, bool>> inlets;
        for (const py::handle i : py::reinterpret_borrow<py::list>(r[1])) {
            const py::tuple t = py::reinterpret_borrow<py::tuple>(i);
            inlets.emplace_back(t[0].cast<std::string>(), t[1].cast<bool>());
        }
        std::vector<std::string> outlets;
        for (const py::handle o : py::reinterpret_borrow<py::list>(r[2]))
            outlets.push_back(o.cast<std::string>());
        const auto required = r[3].cast<std::size_t>();
        const std::size_t n_out = outlets.size();
        Instance inst = Instance::make<PyNode>(ports_of(inlets, outlets), hold(r[0]), inlets.size(),
                                               n_out, required, async);
        if (policy)
            if (const auto p = parse_policy(*policy))
                inst = std::move(inst).with_policy(*p);
        return inst;
    } catch (py::error_already_set &e) {
        return std::unexpected(describe(e).first);
    } catch (const std::exception &e) {
        return std::unexpected(std::string("python: ") + e.what());
    }
}

void stop_worker()
{
    if (Worker *w = Worker::existing())
        w->stop();
}

void register_nodes(Registry &registry)
{
    NodeDoc doc(
        "py", "python",
        "Python code; the first argument names it (`name` in the code). Inlets = parameters "
        "of `def fire(...)`, the return value goes to outlet 0. Also: setup(), on_timer(token), "
        "emit(), post(), schedule(ms, token), "
        "state. @out N outlets, @async runs on the Python worker thread.");
    doc.args = "[name] [args…] [@out N] [@async]";
    registry.add(std::move(doc), create_inline_node);
}

} // namespace hy::python
