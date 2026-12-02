#include "hy/engine/ctx.hpp"

#include <algorithm>

namespace hy {

const Value *Ctx::input(std::size_t inlet) const noexcept
{
    if (inlet >= p_.inputs.slots.size())
        return nullptr;
    const auto &slot = p_.inputs.slots[inlet];
    return slot ? &*slot : nullptr;
}

std::optional<double> Ctx::input_f64(std::size_t inlet) const noexcept
{
    const Value *v = input(inlet);
    return v ? v->as_f64() : std::nullopt;
}

void Ctx::set_input(std::size_t inlet, Value v)
{
    if (inlet < p_.inputs.slots.size())
        p_.inputs.slots[inlet] = std::move(v);
}

bool Ctx::accept(std::size_t inlet, Value v)
{
    Inputs &in = p_.inputs;
    if (inlet >= in.slots.size())
        return false;
    in.slots[inlet] = std::move(v);
    in.fresh[inlet] = true;
    switch (p_.policy) {
    case Policy::Any:
        return true;
    case Policy::HotCold:
        return inlet < p_.ports.inlets.size() && p_.ports.inlets[inlet].hot;
    case Policy::AllReady:
        if (std::ranges::all_of(in.fresh, [](bool f) { return f; })) {
            std::ranges::fill(in.fresh, false);
            return true;
        }
        return false;
    }
    return false;
}

void Ctx::emit(std::size_t outlet, Value v)
{
    Emit &e = p_.out.emplace_back();
    e.outlet = outlet;
    e.value = std::move(v);
}

void Ctx::send_bus(std::string_view name, Value v)
{
    p_.out.push_back({Emit::Kind::Bus, 0, std::string(name), std::move(v)});
}

void Ctx::listen(std::string_view name)
{
    p_.buses[std::string(name)].insert(p_.id);
}

void Ctx::unlisten(std::string_view name)
{
    const auto it = p_.buses.find(std::string(name));
    if (it == p_.buses.end())
        return;
    it->second.erase(p_.id);
    if (it->second.empty())
        p_.buses.erase(it);
}

const Value *Ctx::var(std::string_view name) const
{
    const auto it = p_.vars.find(std::string(name));
    return it == p_.vars.end() ? nullptr : &it->second;
}

void Ctx::set_var(std::string_view name, Value v)
{
    p_.vars.insert_or_assign(std::string(name), std::move(v));
}

TimerId Ctx::schedule_at(Time at, std::uint64_t token)
{
    return p_.sched.timer(at, p_.id, p_.generation, token);
}

TimerId Ctx::schedule_in(std::chrono::nanoseconds delay, std::uint64_t token)
{
    return schedule_at(p_.sched.now() + delay, token);
}

void Ctx::cancel(TimerId timer)
{
    p_.sched.cancel(timer);
}

void Ctx::post(std::string text)
{
    p_.events.push_back(EngineEvent::log(p_.id, std::move(text)));
}

void Ctx::error(std::string message)
{
    if (p_.error && *p_.error == message)
        return;
    p_.events.push_back(EngineEvent::node_error(p_.id, message));
    p_.error = std::move(message);
}

void Ctx::clear_error()
{
    if (p_.error) {
        p_.error.reset();
        p_.events.push_back(EngineEvent::node_ok(p_.id));
    }
}

void Ctx::set_status(std::string text)
{
    std::optional<std::string> now;
    if (!text.empty())
        now = std::move(text);
    if (p_.status == now)
        return;
    p_.status = now;
    p_.events.push_back(EngineEvent::node_status(p_.id, std::move(now)));
}

void Ctx::ui_changed()
{
    p_.ui_dirty.insert(p_.id);
}

NodeSender Ctx::sender() const
{
    return NodeSender(p_.id, p_.generation, p_.io ? p_.io->inbox : std::weak_ptr<Inbox>());
}

bool Ctx::spawn(std::unique_ptr<IoTask> task)
{
    if (p_.io && p_.io->runtime && p_.tasks) {
        IoHandle h = p_.io->runtime->run(std::move(task), sender());
        if (h.valid()) {
            std::erase_if(*p_.tasks, [](const IoHandle &t) { return t.finished(); });
            p_.tasks->push_back(std::move(h));
            return true;
        }
    }
    error("engine has no async runtime");
    return false;
}

} // namespace hy
