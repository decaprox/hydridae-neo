// QtIoRuntime (M9-01): tasks start and stop on the IO thread, are cancelled with their node,
// before they start, and at shutdown (T6); QtTask's reconnect timer.
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <QCoreApplication>
#include <QThread>

#include "catch_amalgamated.hpp"
#include "hy/engine/devices.hpp"
#include "hy/engine/testing.hpp"
#include "hy/io_runtime/qt_io_runtime.hpp"
#include "hy/io_runtime/qt_task.hpp"

using namespace hy;
using namespace std::chrono_literals;

namespace {

QCoreApplication &app()
{
    static int argc = 1;
    static char name[] = "io_runtime_test";
    static char *argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

/// Where and whether the task's calls ran.
struct Record
{
    std::mutex m;
    std::condition_variable cv;
    QThread *start_thread = nullptr, *stop_thread = nullptr, *dtor_thread = nullptr;
    bool started = false, stopped = false, destroyed = false;

    template <class P>
    bool wait(P pred, std::chrono::milliseconds t = 2000ms)
    {
        std::unique_lock lock(m);
        return cv.wait_for(lock, t, [&] { return pred(*this); });
    }
};

class RecordingTask final : public IoTask
{
public:
    explicit RecordingTask(std::shared_ptr<Record> r, bool send = false)
        : r_(std::move(r))
        , send_(send)
    {}
    ~RecordingTask() override
    {
        std::lock_guard lock(r_->m);
        r_->dtor_thread = QThread::currentThread();
        r_->destroyed = true;
        r_->cv.notify_all();
    }
    void start(NodeSender out) override
    {
        {
            std::lock_guard lock(r_->m);
            r_->start_thread = QThread::currentThread();
            r_->started = true;
            r_->cv.notify_all();
        }
        if (send_)
            out.send_value(Value::symbol("hello from io"));
    }
    void stop() override
    {
        std::lock_guard lock(r_->m);
        r_->stop_thread = QThread::currentThread();
        r_->stopped = true;
        r_->cv.notify_all();
    }

private:
    std::shared_ptr<Record> r_;
    bool send_;
};

/// Spawns a RecordingTask on start and forwards what it sends.
class Spawner final : public Node
{
public:
    explicit Spawner(std::shared_ptr<Record> r)
        : r_(std::move(r))
    {}
    void on_start(Ctx &ctx) override
    {
        if (!ctx.spawn(std::make_unique<RecordingTask>(r_, true)))
            ctx.post("spawn failed");
    }
    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Value *v = payload_cast<Value>(msg))
            ctx.emit(0, *v);
    }

private:
    std::shared_ptr<Record> r_;
};

Registry registry_with(std::shared_ptr<Record> r)
{
    Registry reg;
    reg.add(NodeDoc("spawner", "test", "spawns an IO task"),
            [r](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                return Instance::make<Spawner>(Ports{}.outlet("out", PortType::Any, ""), r);
            });
    return reg;
}

} // namespace

TEST_CASE("a task starts and stops on the IO thread", "[io]")
{
    app();
    io::QtIoRuntime rt;
    auto r = std::make_shared<Record>();
    IoHandle h = rt.run(std::make_unique<RecordingTask>(r), NodeSender{});
    REQUIRE(h.valid());
    REQUIRE(r->wait([](Record &x) { return x.started; }));
    REQUIRE(rt.running() == 1);
    h.cancel();
    REQUIRE(r->wait([](Record &x) { return x.destroyed; }));
    REQUIRE(r->stopped);
    REQUIRE(r->start_thread == rt.thread());
    REQUIRE(r->stop_thread == rt.thread());
    REQUIRE(r->dtor_thread == rt.thread());
    REQUIRE(h.finished());
    REQUIRE(rt.running() == 0);
    h.cancel(); // idempotent
}

TEST_CASE("a task cancelled before it starts never starts", "[io]")
{
    app();
    io::QtIoRuntime rt;
    // hold the IO thread so that the task cannot start yet
    std::mutex gate;
    gate.lock();
    rt.post([&gate] { std::lock_guard l(gate); });
    auto r = std::make_shared<Record>();
    IoHandle h = rt.run(std::make_unique<RecordingTask>(r), NodeSender{});
    h.cancel();
    gate.unlock();
    REQUIRE(r->wait([](Record &x) { return x.destroyed; }));
    REQUIRE(!r->started);
    REQUIRE(!r->stopped);
    REQUIRE(r->dtor_thread == rt.thread());
}

TEST_CASE("post runs functions on the IO thread in order", "[io]")
{
    app();
    io::QtIoRuntime rt;
    std::mutex m;
    std::condition_variable cv;
    std::vector<int> order;
    QThread *where = nullptr;
    for (int i = 0; i < 5; ++i)
        rt.post([&, i] {
            std::lock_guard l(m);
            order.push_back(i);
            where = QThread::currentThread();
            cv.notify_all();
        });
    std::unique_lock l(m);
    REQUIRE(cv.wait_for(l, 2s, [&] { return order.size() == 5; }));
    REQUIRE(order == std::vector{0, 1, 2, 3, 4});
    REQUIRE(where == rt.thread());
}

TEST_CASE("shutdown stops running tasks and refuses new ones (T6)", "[io]")
{
    app();
    auto r = std::make_shared<Record>();
    io::QtIoRuntime rt;
    IoHandle h = rt.run(std::make_unique<RecordingTask>(r), NodeSender{});
    REQUIRE(r->wait([](Record &x) { return x.started; }));
    rt.shutdown();
    REQUIRE(r->stopped);
    REQUIRE(r->destroyed);
    REQUIRE(r->stop_thread == rt.thread());
    REQUIRE(
        !rt.run(std::make_unique<RecordingTask>(std::make_shared<Record>()), NodeSender{}).valid());
    h.cancel(); // after shutdown: nothing happens
    rt.shutdown();
}

TEST_CASE("a node's task talks to it and is stopped when the node goes", "[io]")
{
    app();
    auto r = std::make_shared<Record>();
    io::QtIoRuntime rt;
    Engine engine(registry_with(r), ClockMode::Real);
    engine.set_runtime(&rt);
    const NodeId n = *engine.add_node_text("spawner");
    const auto probe = testing::probe(engine, n, 0);
    testing::run_until(engine, 2000ms, [&] { return probe.len() >= 1; });
    REQUIRE(probe.take() == std::vector{Value::symbol("hello from io")});
    REQUIRE(r->start_thread == rt.thread());

    REQUIRE(engine.remove_node(n).has_value());
    REQUIRE(r->wait([](Record &x) { return x.destroyed; }));
    REQUIRE(r->stopped);
    REQUIRE(r->stop_thread == rt.thread());
}

TEST_CASE("recreating a node cancels its old task", "[io]")
{
    app();
    auto r = std::make_shared<Record>();
    io::QtIoRuntime rt;
    Engine engine(registry_with(r), ClockMode::Real);
    engine.set_runtime(&rt);
    const NodeId n = *engine.add_node_text("spawner");
    REQUIRE(r->wait([](Record &x) { return x.started; }));
    REQUIRE(engine.set_args(n, {Value::from(1)}).has_value());
    REQUIRE(r->wait([](Record &x) { return x.stopped; }));
}

TEST_CASE("without a runtime spawn is an error", "[io]")
{
    auto r = std::make_shared<Record>();
    testing::Harness h(registry_with(r));
    const NodeId n = h.add("spawner");
    REQUIRE(h.error(n) == "engine has no async runtime");
}

namespace {

/// Connects, "fails", and reconnects after a short delay, counting attempts.
class Flaky final : public io::QtTask
{
public:
    explicit Flaky(std::shared_ptr<std::atomic<int>> attempts)
        : attempts_(std::move(attempts))
    {}

private:
    void on_start() override { attempt(); }
    void attempt()
    {
        ++*attempts_;
        reconnect_later([this] { attempt(); }, 10ms);
    }
    std::shared_ptr<std::atomic<int>> attempts_;
};

} // namespace

TEST_CASE("QtTask reconnects until it is stopped", "[io]")
{
    app();
    io::QtIoRuntime rt;
    auto attempts = std::make_shared<std::atomic<int>>(0);
    IoHandle h = rt.run(std::make_unique<Flaky>(attempts), NodeSender{});
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (*attempts < 3 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    REQUIRE(*attempts >= 3);
    h.cancel();
    while (!h.finished() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(5ms);
    const int after = *attempts;
    std::this_thread::sleep_for(60ms);
    REQUIRE(*attempts == after);
    REQUIRE(devices::reconnect_interval == 2000ms);
}

TEST_CASE("device helpers: status and secrets", "[devices]")
{
    REQUIRE(!devices::secret_from_env("HY_TEST_SURELY_UNSET_VARIABLE"));
    ::setenv("HY_TEST_SECRET", "s3cret", 1);
    REQUIRE(devices::secret_from_env("HY_TEST_SECRET") == "s3cret");
    ::setenv("HY_TEST_SECRET", "", 1);
    REQUIRE(!devices::secret_from_env("HY_TEST_SECRET"));
}
