// `midiin`, `midiout`, `midiparse`, `midi.ports` on RtMidi. midiin's callback runs on RtMidi's own
// thread and reaches the node through its NodeSender. Texts follow rust:crates/hy-io-midi.
#include "hy/io_midi/nodes.hpp"

#include <memory>

#include <RtMidi.h>

#include "hy/io_midi/midi.hpp"

namespace hy::io_midi {

namespace {

constexpr const char *client = "hydridae";

template <class M>
std::expected<std::vector<std::string>, std::string> port_names(M &m)
{
    std::vector<std::string> out;
    try {
        const unsigned n = m.getPortCount();
        for (unsigned i = 0; i < n; ++i)
            out.push_back(m.getPortName(i));
    } catch (const RtMidiError &e) {
        return std::unexpected(e.getMessage());
    }
    return out;
}

std::string no_port(const std::optional<std::string> &want, std::string_view dir)
{
    return want ? "no MIDI " + std::string(dir) + " port matching `" + *want + "`"
                : "no MIDI " + std::string(dir) + " ports";
}

/// A message from the RtMidi thread.
struct Raw
{
    Bytes bytes;
};

class MidiIn final : public Node
{
public:
    explicit MidiIn(std::optional<std::string> want)
        : want_(std::move(want))
    {}

    void on_start(Ctx &ctx) override { open(ctx); }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        if (const Symbol *s = v.get_if<Symbol>(); s && s->view() != "open")
            want_ = std::string(s->view());
        open(ctx);
    }

    void on_async(Ctx &ctx, AsyncMsg msg) override
    {
        if (const Raw *r = payload_cast<Raw>(msg)) {
            std::vector<Value> items;
            for (const std::uint8_t b : r->bytes)
                items.push_back(Value::from(std::int64_t{b}));
            ctx.emit(0, Value::list(std::move(items)));
        }
    }

    void on_stop() override { in_.reset(); }

private:
    static void callback(double, std::vector<unsigned char> *message, void *user)
    {
        if (message)
            static_cast<NodeSender *>(user)->send_value(
                Raw{Bytes(message->begin(), message->end())});
    }

    void open(Ctx &ctx)
    {
        in_.reset();
        sender_ = std::make_unique<NodeSender>(ctx.sender());
        try {
            auto in = std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED, client);
            in->ignoreTypes(false, false, false);
            auto names = port_names(*in);
            if (!names) {
                ctx.error(names.error());
                return;
            }
            const auto i = pick(*names, want_);
            if (!i) {
                ctx.error(no_port(want_, "input"));
                return;
            }
            in->setCallback(&MidiIn::callback, sender_.get());
            in->openPort(static_cast<unsigned>(*i), "hydridae-in");
            in_ = std::move(in);
            ctx.clear_error();
            ctx.set_status("in: " + (*names)[*i]);
            ctx.emit(1, Value::string((*names)[*i]));
        } catch (const RtMidiError &e) {
            ctx.error(e.getMessage());
        }
    }

    std::optional<std::string> want_;
    std::unique_ptr<NodeSender> sender_; // outlives in_ (declared first, destroyed last)
    std::unique_ptr<RtMidiIn> in_;
};

class MidiOut final : public Node
{
public:
    explicit MidiOut(std::optional<std::string> want)
        : want_(std::move(want))
    {}

    void on_start(Ctx &ctx) override { open(ctx); }

    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        if (const Symbol *s = v.get_if<Symbol>()) {
            if (s->view() != "open")
                want_ = std::string(s->view());
            open(ctx);
            return;
        }
        auto bytes = encode(v);
        if (!bytes) {
            ctx.error(bytes.error());
            return;
        }
        if (!out_) {
            ctx.error("no MIDI output open");
            return;
        }
        try {
            out_->sendMessage(bytes->data(), bytes->size());
        } catch (const RtMidiError &e) {
            ctx.error("send: " + e.getMessage());
        }
    }

    void on_stop() override { out_.reset(); }

private:
    void open(Ctx &ctx)
    {
        out_.reset();
        try {
            auto out = std::make_unique<RtMidiOut>(RtMidi::UNSPECIFIED, client);
            auto names = port_names(*out);
            if (!names) {
                ctx.error(names.error());
                return;
            }
            const auto i = pick(*names, want_);
            if (!i) {
                ctx.error(no_port(want_, "output"));
                return;
            }
            out->openPort(static_cast<unsigned>(*i), "hydridae-out");
            out_ = std::move(out);
            ctx.clear_error();
            ctx.set_status("open");
        } catch (const RtMidiError &e) {
            ctx.error(e.getMessage());
        }
    }

    std::optional<std::string> want_;
    std::unique_ptr<RtMidiOut> out_;
};

class MidiParse final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value v) override
    {
        auto p = parse(v);
        if (!p)
            ctx.error(p.error());
        else
            ctx.emit(p->outlet, std::move(p->value));
    }
};

class MidiPorts final : public Node
{
public:
    void on_input(Ctx &ctx, std::size_t, Value) override
    {
        for (const auto &[outlet, r] :
             {std::pair{1, output_ports()}, std::pair{0, input_ports()}}) {
            if (!r) {
                ctx.error(r.error());
                continue;
            }
            std::vector<Value> names;
            for (const std::string &n : *r)
                names.push_back(Value::string(n));
            ctx.emit(static_cast<std::size_t>(outlet), Value::list(std::move(names)));
        }
    }
};

std::optional<std::string> port_arg(std::span<const Value> args, const Attrs &attrs)
{
    const Value *v = nullptr;
    if (const auto it = attrs.find("port"); it != attrs.end())
        v = &it->second;
    else if (!args.empty())
        v = &args[0];
    if (!v)
        return std::nullopt;
    if (const StringPtr *s = v->get_if<StringPtr>())
        return *s ? **s : std::string();
    return to_string(*v);
}

} // namespace

std::expected<std::vector<std::string>, std::string> input_ports()
{
    try {
        RtMidiIn m(RtMidi::UNSPECIFIED, client);
        return port_names(m);
    } catch (const RtMidiError &e) {
        return std::unexpected(e.getMessage());
    }
}

std::expected<std::vector<std::string>, std::string> output_ports()
{
    try {
        RtMidiOut m(RtMidi::UNSPECIFIED, client);
        return port_names(m);
    } catch (const RtMidiError &e) {
        return std::unexpected(e.getMessage());
    }
}

void register_nodes(Registry &registry)
{
    NodeDoc in("midiin", "midi",
               "MIDI input: raw messages as byte lists (use midiparse). Port: first argument or "
               "@port (substring of the name); a symbol on the inlet switches ports.");
    in.args = "[port-name-part]";
    registry.add(std::move(in),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     return Instance::make<MidiIn>(
                         Ports{}
                             .hot("control", PortType::Any, "open, or a port name to switch")
                             .outlet("message", PortType::List, "raw bytes")
                             .outlet("port", PortType::String, "name of the opened port"),
                         port_arg(args, attrs));
                 });
    NodeDoc out("midiout", "midi",
                "MIDI output. Accepts raw byte lists or `note p v [ch]`, `off p [v] [ch]`, `cc n "
                "v [ch]`, `pgm n [ch]`, `bend v [ch]`.");
    out.args = "[port-name-part]";
    registry.add(std::move(out),
                 [](std::span<const Value> args,
                    const Attrs &attrs) -> std::expected<Instance, std::string> {
                     return Instance::make<MidiOut>(
                         Ports{}.hot("message", PortType::Any,
                                     "bytes or note/cc/pgm/bend message; a symbol switches ports"),
                         port_arg(args, attrs));
                 });
    registry.add(
        NodeDoc("midiparse", "midi",
                "Splits raw MIDI messages by kind (right-hand outlets: realtime clock/start/stop, "
                "others)."),
        [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
            Ports p = Ports{}.hot("bytes", PortType::Any, "raw MIDI message");
            for (const auto &[n, d] : {
                     std::pair{"note", "pitch velocity channel (velocity 0 = off)"},
                     std::pair{"cc", "controller value channel"},
                     std::pair{"program", "program channel"},
                     std::pair{"bend", "-8192..8191 channel"},
                     std::pair{"aftertouch", "pressure channel, or pitch pressure channel (poly)"},
                     std::pair{"realtime", "clock, start, continue, stop"},
                     std::pair{"other", "anything else, raw"},
                 })
                p = std::move(p).outlet(n, PortType::Any, d);
            return Instance::make<MidiParse>(std::move(p));
        });
    // the ports present now, for the inspector (X-30)
    const auto names = [](auto ports) {
        return [ports] {
            std::vector<Choice> list;
            if (const auto r = ports())
                for (const std::string &n : *r)
                    list.push_back({n, {}});
            return list;
        };
    };
    registry.add_choices("midiin", "0", names([] { return input_ports(); }));
    registry.add_choices("midiin", "@port", names([] { return input_ports(); }));
    registry.add_choices("midiout", "0", names([] { return output_ports(); }));
    registry.add_choices("midiout", "@port", names([] { return output_ports(); }));
    registry.add(NodeDoc("midi.ports", "midi",
                         "Lists MIDI input (left) and output (right) port names on any input."),
                 [](std::span<const Value>, const Attrs &) -> std::expected<Instance, std::string> {
                     return Instance::make<MidiPorts>(Ports{}
                                                          .hot("bang", PortType::Any, "")
                                                          .outlet("inputs", PortType::List, "")
                                                          .outlet("outputs", PortType::List, ""));
                 });
}

} // namespace hy::io_midi
