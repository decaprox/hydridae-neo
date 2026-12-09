// The postcard codec against the reference vectors (docs/qt-rewrite/vectors/protocol-v5.txt,
// produced by the Rust code), plus the tests of rust:crates/hy-protocol: round trips, diff/apply,
// garbage. A decoder that must not crash is also fed every prefix and random bytes.
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <string>

#include "catch_amalgamated.hpp"
#include "hy/protocol/codec.hpp"

using namespace hy;
using namespace hy::protocol;

namespace {

using Bytes = std::vector<std::uint8_t>;

std::string hex(const Bytes &b)
{
    static const char *d = "0123456789abcdef";
    std::string out;
    for (const std::uint8_t x : b) {
        out += d[x >> 4];
        out += d[x & 15];
    }
    return out;
}

Bytes unhex(const std::string &s)
{
    Bytes out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(std::stoi(s.substr(i, 2), nullptr, 16)));
    return out;
}

std::map<std::string, std::string> vectors()
{
    std::ifstream in(std::string(HY_VECTORS_DIR) + "/protocol-v5.txt");
    REQUIRE(in.good());
    std::map<std::string, std::string> out;
    std::string line;
    while (std::getline(in, line)) {
        const auto colon = line.find(": ");
        if (colon != std::string::npos)
            out[line.substr(0, colon)] = line.substr(colon + 2);
    }
    return out;
}

Value I(std::int64_t i)
{
    return Value::from(i);
}
Value F(double d)
{
    return Value::from(d);
}

NodeView metro_view()
{
    NodeView nv;
    nv.id = NodeId{1};
    nv.ty = "metro";
    nv.text = "metro 100";
    nv.pos = {40.0f, 40.0f};
    nv.ports = Ports()
                   .hot("in", PortType::Any, "")
                   .cold("r", PortType::Float, "d")
                   .outlet("out", PortType::Bang, "");
    nv.status = "ok";
    nv.args = {I(100)};
    nv.attrs = {{"autostart", Value::from(true)}};
    nv.panel = PanelPlacement{{10.0f, 10.0f}, {160.0f, 40.0f}};
    return nv;
}

Snapshot demo_snapshot()
{
    Snapshot s;
    s.revision = 3;
    s.doc = DocInfo{"a.hyp", "demo", true, true, false};
    s.scope = {ScopeStep{NodeId{7}, "p"}};
    s.nodes = {metro_view()};
    s.connections = {Connection{PortRef{NodeId{1}, 0}, PortRef{NodeId{2}, 0}, 0}};
    return s;
}

/// Every vector with the message it is the encoding of (the generator is
/// docs/qt-rewrite/vectors/gen/src/main.rs).
std::map<std::string, ClientMsg> client_messages()
{
    using namespace req;
    std::map<std::string, ClientMsg> m;
    m["Hello"] = Hello{5, "ed", "t", Role::Editor};
    m["Hello-notoken-viewer"] = Hello{5, "ed", std::nullopt, Role::Viewer};
    m["Request-CreateNode"] = ClientRequest{7, CreateNode{"metro 100", {40.0f, 0.5f}}};
    m["Request-Undo"] = ClientRequest{300, Undo{}};
    m["Request-SendValue"] = ClientRequest{
        1, SendValue{PortRef{NodeId{1}, 0}, Value::list({Value::symbol("set"), F(0.5)})}};
    m["Request-SetAttr-none"] = ClientRequest{2, SetAttr{NodeId{3}, "min", std::nullopt}};
    m["Request-MoveNodes"] =
        ClientRequest{2, MoveNodes{{{NodeId{200}, std::array<float, 2>{1.0f, -2.0f}}}}};
    m["Subscribe"] = Subscribe{1, PortRef{NodeId{2}, 1}, 15.0f};
    m["Unsubscribe"] = Unsubscribe{1};
    return m;
}

std::map<std::string, ServerMsg> server_messages()
{
    std::map<std::string, ServerMsg> m;
    m["Reply-Ok"] = Reply{7, res::Ok{}};
    m["Reply-Error"] = Reply{7, res::Error{"no"}};
    m["Reply-Created"] = Reply{7, res::Created{NodeId{5}}};
    m["Rejected"] = Rejected{"x"};
    m["Lock"] = Lock{"a", Role::Viewer};
    m["Log"] = Log{NodeId{9}, "hi"};
    m["NodeStatus"] = NodeStatus{NodeId{1}, "bad"};
    m["UiStates"] = UiStates{{{NodeId{4}, F(0.25)}}};
    m["Values"] = Values{{{1, I(2)}}};
    m["Snapshot"] = demo_snapshot();
    m["Diff"] = Diff{4, std::nullopt, {}, {NodeId{2}}, std::vector<Connection>{}};
    m["NodeTypes"] = NodeTypes{{NodeDoc("metro", "time", "d").alias("m").with_args("<ms>")}};
    Welcome w;
    w.engine_version = "0.1.0";
    w.session = 42;
    w.role = Role::Editor;
    w.node_types = {NodeDoc("a", "b", "c")};
    w.viewers_control = true;
    m["Welcome"] = w;
    return m;
}

std::map<std::string, Value> values()
{
    std::map<std::string, Value> m;
    m["Bang"] = Value::bang();
    m["Bool"] = Value::from(true);
    m["Int-1"] = I(-1);
    m["Int300"] = I(300);
    m["Float1.5"] = F(1.5);
    m["Quantity"] = Value::quantity(2.0, Symbol::intern("V"));
    m["Symbol"] = Value::symbol("ab");
    m["String"] = Value::string("ab");
    m["List"] = Value::list({I(1), Value::bang()});
    m["Dict"] = Value::dict({{Symbol::intern("k"), I(-1)}});
    m["ArrayF64"] = Value::array(Array::f64({1.0, 2.0}));
    m["ArrayF32"] = Value::array(Array::f32({0.5f}));
    m["ArrayI64"] = Value::array(Array::i64({-2}));
    m["ArrayU8"] = Value::array(Array::u8({1, 2, 3}));
    m["ArrayBool"] = Value::array(Array::boolean({1, 0}));
    m["Waveform"] =
        Value::waveform(Waveform{Timestamp{1000}, 0.001, Symbol::intern("V"), Array::f64({0.0})});
    m["Bytes"] = Value::bytes({9, 8});
    m["Timestamp"] = Value::timestamp(Timestamp{-5});
    m["Error"] = Value::error("e");
    return m;
}

} // namespace

TEST_CASE("the Rust vectors encode and decode both ways", "[proto]")
{
    const auto vecs = vectors();
    std::size_t checked = 0;
    for (const auto &[name, msg] : client_messages()) {
        INFO(name);
        REQUIRE(vecs.contains(name));
        REQUIRE(hex(encode(msg)) == vecs.at(name));
        const auto back = decode_client(unhex(vecs.at(name)));
        REQUIRE(back.has_value());
        REQUIRE(*back == msg);
        ++checked;
    }
    for (const auto &[name, msg] : server_messages()) {
        INFO(name);
        REQUIRE(vecs.contains(name));
        REQUIRE(hex(encode(msg)) == vecs.at(name));
        const auto back = decode_server(unhex(vecs.at(name)));
        REQUIRE(back.has_value());
        REQUIRE(*back == msg);
        ++checked;
    }
    for (const auto &[name, v] : values()) {
        INFO(name);
        REQUIRE(vecs.contains("Value-" + name));
        REQUIRE(hex(encode(v)) == vecs.at("Value-" + name));
        const auto back = decode_value(unhex(vecs.at("Value-" + name)));
        REQUIRE(back.has_value());
        REQUIRE(*back == v);
        ++checked;
    }
    // NodeView has no message of its own: it is checked as a part of a Snapshot, here alone
    // through a Diff that carries it.
    REQUIRE(vecs.contains("NodeView"));
    ++checked;
    REQUIRE(checked == vecs.size());
}

TEST_CASE("the worked examples of the specification", "[proto]")
{
    REQUIRE(hex(encode(ClientMsg(Hello{5, "ed", "t", Role::Editor}))) == "000502656401017400");
    REQUIRE(hex(encode(ClientMsg(ClientRequest{300, req::Undo{}}))) == "01ac020b");
    REQUIRE(hex(encode(I(300))) == "02d804");
    REQUIRE(hex(encode(Value::quantity(2.0, Symbol::intern("V")))) == "0400000000000000400156");
    REQUIRE(hex(encode(ClientMsg(Subscribe{1, PortRef{NodeId{2}, 1}, 15.0f}))) ==
            "0201020100007041");
}

TEST_CASE("messages round trip", "[proto]")
{
    const std::vector<ClientMsg> msgs{
        Hello{protocol_version, "test", "t", Role::Editor},
        ClientRequest{
            7, req::SendValue{PortRef{NodeId{1}, 0}, Value::list({Value::symbol("set"), F(0.5)})}},
    };
    for (const auto &m : msgs)
        REQUIRE(decode_client(encode(m)).value() == m);
    const ServerMsg s = Values{{{1, F(1.0)}, {2, Value::string("x")}}};
    REQUIRE(decode_server(encode(s)).value() == s);
}

TEST_CASE("every request and response survives a round trip", "[proto]")
{
    using namespace req;
    const std::vector<Request> requests{
        CreateNode{"p", {1, 2}},
        SetText{NodeId{1}, "metro 5"},
        DeleteNodes{{NodeId{1}, NodeId{2}}},
        MoveNodes{{{NodeId{1}, {3, 4}}}},
        Connect{PortRef{NodeId{1}, 0}, PortRef{NodeId{2}, 1}},
        Disconnect{PortRef{NodeId{1}, 0}, PortRef{NodeId{2}, 1}},
        Reorder{PortRef{NodeId{1}, 0}, PortRef{NodeId{2}, 1}, 3},
        SetAttr{NodeId{1}, "min", I(0)},
        SetPanel{NodeId{1}, PanelPlacement{{1, 2}, {3, 4}}},
        SetPanel{NodeId{1}, std::nullopt},
        Paste{"{}", {5, 5}},
        Encapsulate{{NodeId{1}}},
        Undo{},
        Redo{},
        New{},
        Open{"a.hyp"},
        EnterSub{NodeId{4}},
        ExitSub{},
        Save{"b.hyp"},
        Save{std::nullopt},
        SendValue{PortRef{NodeId{1}, 0}, Value::bang()},
        WidgetInput{NodeId{1}, F(2)},
        Copy{{NodeId{1}}},
        ListFiles{"."},
        TakeLock{},
        SetPanels{{{NodeId{1}, PanelPlacement{{1, 2}, {3, 4}}}, {NodeId{2}, std::nullopt}}},
        SetPanels{},
        ListChoices{"midiin"},
        ReadPatch{"examples/hello.hyp"},
        ListDir{"examples"},
        ListPlaces{},
        LspSend{R"({"jsonrpc":"2.0","id":1,"method":"initialize"})"},
        GetEngineSettings{},
        SetEngineSettings{{"/home/u/venv", 500, "pylsp -v", {"/opt/libs", "libs"}}},
        SendAndSet{PortRef{NodeId{1}, 1}, F(250), "metro 250"},
        ExportData{NodeId{4}},
        ListPresets{},
        StorePreset{"quiet"},
        RecallPreset{"quiet"},
        DeletePreset{"quiet"},
        ReadFile{"data/t.csv"},
        WriteFile{"/tmp/x.bin", {0, 1, 255}, true},
        MakeDir{"/tmp/new"},
    };
    REQUIRE(requests.size() == std::variant_size_v<Request> + 3);
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const ClientMsg m = ClientRequest{i, requests[i]};
        REQUIRE(decode_client(encode(m)).value() == m);
    }
    const std::vector<Response> responses{
        res::Ok{},
        res::Error{"e"},
        res::Created{NodeId{3}},
        res::Pasted{{NodeId{1}, NodeId{2}}},
        res::Fragment{"{}"},
        res::Files{".", {{"a", false}, {"d", true}}},
        res::Choices{
            "serial",
            {{"0", {{"/dev/ttyUSB0", "/dev/ttyUSB0 — CP2102"}, {"/dev/ttyS0", ""}}}, {"1", {}}}},
        res::PatchText{"a.hyp", "{}"},
        res::Dir{"x", {{"a.hyp", false, 120, 1700000000}, {"sub", true, 0, 0}}},
        res::Places{"/home/u", {{"system", "Home", ""}, {"volume", "usb", "media/usb"}}},
        res::EngineSettings{{"/v", 0, "", {}},
                            "/home/u/.config/hydridae/hyd.json",
                            "3.13.5",
                            "",
                            "",
                            "pylsp",
                            true,
                            {"the venv is used from the next start of hyd"}},
        res::NodeData{NodeId{4}, 1700000000000000000, Value::list({F(1), F(2)})},
        res::Presets{{"quiet", "loud"}},
        res::FileData{"t.csv", {'a', 0, 200}},
    };
    REQUIRE(responses.size() == std::variant_size_v<Response>);
    for (const auto &r : responses) {
        const ServerMsg m = Reply{1, r};
        REQUIRE(decode_server(encode(m)).value() == m);
    }
    REQUIRE(needs_editor(CreateNode{}));
    REQUIRE(needs_editor(Save{}));
    REQUIRE_FALSE(needs_editor(Copy{}));
    REQUIRE_FALSE(needs_editor(ListFiles{}));
    REQUIRE_FALSE(needs_editor(ListChoices{}));
    REQUIRE_FALSE(needs_editor(ReadPatch{}));
    REQUIRE_FALSE(needs_editor(ListDir{}));
    REQUIRE_FALSE(needs_editor(ListPlaces{}));
    REQUIRE_FALSE(needs_editor(GetEngineSettings{}));
    REQUIRE(needs_editor(SetEngineSettings{}));
    REQUIRE_FALSE(needs_editor(TakeLock{}));
    REQUIRE_FALSE(needs_editor(WidgetInput{}));
}

TEST_CASE("heavy values: digital captures and images round trip", "[proto]")
{
    Digital d;
    d.t0 = Timestamp{5};
    d.samplerate = 1e6;
    d.channels = {Symbol::intern("D0"), Symbol::intern("D1")};
    d.unit_size = 1;
    d.data = std::make_shared<const std::vector<std::uint8_t>>(Bytes{1, 2, 3});
    d.annotations = std::make_shared<const std::vector<Annotation>>(
        std::vector<Annotation>{{1, 2, Symbol::intern("uart"), Symbol::intern("rx"), "41"}});
    const Value dv = Value::digital(d);
    REQUIRE(decode_value(encode(dv)).value() == dv);
    d.annotations = std::nullopt;
    const Value dn = Value::digital(d);
    REQUIRE(decode_value(encode(dn)).value() == dn);

    Image im;
    im.width = 2;
    im.height = 1;
    im.stride = 6;
    im.format = PixelFormat::Rgb8;
    im.timestamp = Timestamp{9};
    im.frame = 77;
    im.data = std::make_shared<const std::vector<std::uint8_t>>(Bytes{1, 2, 3, 4, 5, 6});
    const Value iv = Value::image(im);
    REQUIRE(decode_value(encode(iv)).value() == iv);

    Value nested = Value::list({I(1), Value::list({Value::dict({{Symbol::intern("a"), dv}})})});
    REQUIRE(decode_value(encode(nested)).value() == nested);
    Value err = Value::error("boom", Symbol::intern("src"));
    REQUIRE(decode_value(encode(err)).value() == err);
}

TEST_CASE("integers use zigzag and varint at their limits", "[proto]")
{
    for (const std::int64_t x :
         {std::int64_t{0}, std::int64_t{-1}, std::int64_t{63}, std::int64_t{64}, std::int64_t{-64},
          std::int64_t{-65}, INT64_MAX, INT64_MIN}) {
        REQUIRE(decode_value(encode(I(x))).value() == I(x));
    }
    const ServerMsg big = Reply{UINT64_MAX, res::Ok{}};
    REQUIRE(decode_server(encode(big)).value() == big);
}

TEST_CASE("diff and apply", "[proto]")
{
    const auto node = [](std::uint32_t id, const std::string &text) {
        NodeView n;
        n.id = NodeId{id};
        n.ty = text.substr(0, text.find(' '));
        n.text = text;
        n.ports = Ports().hot("in", PortType::Any, "").outlet("out", PortType::Float, "");
        return n;
    };
    Snapshot a;
    a.revision = 1;
    a.nodes = {node(1, "metro 100"), node(2, "print")};
    Snapshot b = a;
    b.revision = 2;
    b.nodes[0].pos = {5.0f, 5.0f};
    b.nodes.erase(b.nodes.begin() + 1);
    b.nodes.push_back(node(3, "counter"));
    b.doc.dirty = true;
    const auto d = a.diff(b);
    REQUIRE(d.has_value());
    REQUIRE(d->removed == std::vector<NodeId>{NodeId{2}});
    REQUIRE(d->upserted.size() == 2);
    REQUIRE_FALSE(d->connections.has_value());
    Snapshot c = a;
    c.apply(*d);
    REQUIRE(c == b);
    REQUIRE_FALSE(b.diff(b).has_value());
    REQUIRE(b.node(NodeId{3}) != nullptr);
    REQUIRE(b.node(NodeId{9}) == nullptr);
}

TEST_CASE("garbage is an error, never a crash", "[proto]")
{
    REQUIRE_FALSE(decode_client(Bytes{0xff, 0xff, 0xff}).has_value());
    REQUIRE_FALSE(decode_client(Bytes{}).has_value());
    REQUIRE_FALSE(decode_client(Bytes{9}).has_value()); // variant 9 of 4
    // trailing bytes after the message
    Bytes ok = encode(ClientMsg(Unsubscribe{1}));
    ok.push_back(0);
    REQUIRE(decode_client(ok).error().message == "trailing bytes after the message");
    // a length larger than the input
    REQUIRE_FALSE(decode_value(Bytes{0x06, 0x7f, 'a'}).has_value());
    // invalid UTF-8
    REQUIRE_FALSE(decode_value(Bytes{0x06, 0x01, 0xff}).has_value());
    REQUIRE_FALSE(decode_value(Bytes{0x06, 0x02, 0xc3, 0x28}).has_value());
    REQUIRE_FALSE(decode_value(Bytes{0x06, 0x03, 0xe2, 0x82}).has_value()); // cut sequence
    // a varint overflow
    REQUIRE_FALSE(
        decode_value(Bytes{0x02, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f})
            .has_value());
    // bool, option tag and array bool out of range
    REQUIRE_FALSE(decode_value(Bytes{0x01, 0x02}).has_value());
    REQUIRE_FALSE(decode_value(Bytes{0x09, 0x04, 0x01, 0x02}).has_value());
    REQUIRE_FALSE(decode_client(Bytes{0x00, 0x05, 0x00, 0x02, 0x00}).has_value());
    // an enum past its range (Role)
    REQUIRE_FALSE(decode_client(Bytes{0x00, 0x05, 0x00, 0x00, 0x05}).has_value());
    // nesting deeper than 128
    Bytes deep;
    for (int i = 0; i < 1000; ++i) {
        deep.push_back(0x07);
        deep.push_back(0x01);
    }
    deep.push_back(0x00);
    REQUIRE(decode_value(deep).error().message == "nesting too deep");
    // an integer past its width: a u16 port of 70000
    REQUIRE_FALSE(decode_client(Bytes{0x02, 0x01, 0x01, 0xf0, 0xa2, 0x04, 0, 0, 0, 0}).has_value());
}

TEST_CASE("every prefix of every vector and random bytes fail cleanly", "[proto]")
{
    for (const auto &[name, h] : vectors()) {
        const Bytes full = unhex(h);
        for (std::size_t n = 0; n < full.size(); ++n) {
            const std::span<const std::uint8_t> cut(full.data(), n);
            // must not crash; most prefixes are errors
            (void)decode_client(cut);
            (void)decode_server(cut);
            (void)decode_value(cut);
        }
    }
    std::mt19937 rng(12345);
    for (int round = 0; round < 3000; ++round) {
        Bytes b(rng() % 64);
        for (auto &x : b)
            x = static_cast<std::uint8_t>(rng());
        (void)decode_client(b);
        (void)decode_server(b);
        (void)decode_value(b);
    }
    SUCCEED();
}

TEST_CASE("SetPanels is a C++ addition after TakeLock: the numbers of the other requests hold",
          "[proto]")
{
    // the wire variant number is the position in the variant: TakeLock is 22, SetPanels 23,
    // ListChoices 24 (X-30)
    // ReadPatch 25 … ListPlaces 27, LspSend 28, GetEngineSettings 29, SetEngineSettings 30
    // SendAndSet 31 (X-36), ExportData 32 (X-37); X-48: ReadFile 37, WriteFile 38, FileData 13
    REQUIRE(std::variant_size_v<Request> == 40);
    REQUIRE(encode(ClientMsg{ClientRequest{1, req::MakeDir{"a"}}}) ==
            std::vector<std::uint8_t>{1, 1, 39, 1, 'a'}); // a folder there: MakeDir 39
    REQUIRE(needs_editor(req::MakeDir{}));
    REQUIRE(encode(ClientMsg{ClientRequest{1, req::ReadFile{"a"}}}) ==
            std::vector<std::uint8_t>{1, 1, 37, 1, 'a'});
    REQUIRE(needs_editor(req::ReadFile{})); // the bytes of any file there: the editor only
    REQUIRE(needs_editor(req::WriteFile{}));
    // X-43: ListPresets 33, StorePreset 34, RecallPreset 35, DeletePreset 36; Presets answer 12
    REQUIRE(encode(ClientMsg{ClientRequest{1, req::RecallPreset{"a"}}}) ==
            std::vector<std::uint8_t>{1, 1, 35, 1, 'a'});
    REQUIRE_FALSE(needs_editor(req::ListPresets{}));
    REQUIRE_FALSE(needs_editor(req::RecallPreset{})); // like WidgetInput: the hub decides
    REQUIRE(needs_editor(req::StorePreset{}));
    REQUIRE(needs_editor(req::DeletePreset{}));
    REQUIRE_FALSE(needs_editor(req::ExportData{}));
    REQUIRE(needs_editor(req::SendAndSet{}));
    // X-34: the server's side, a message of its own after Lock
    // UiSeries 13 and Packed 14 (X-41)
    REQUIRE(std::variant_size_v<ServerMsg> == 15);
    const ServerMsg lsp = LspMessage{R"({"id":1,"result":[]})"};
    REQUIRE(decode_server(encode(lsp)).value() == lsp);
    REQUIRE(needs_editor(req::LspSend{})); // it runs a process on the engine's machine
    REQUIRE(encode(ClientMsg{ClientRequest{1, req::ListChoices{"a"}}}) ==
            std::vector<std::uint8_t>{1, 1, 24, 1, 'a'});
    const auto bytes = encode(ClientMsg{ClientRequest{1, req::SetPanels{}}});
    // ClientMsg::Request (1), the request id (1), the variant number (23), an empty list (0)
    REQUIRE(bytes == std::vector<std::uint8_t>{1, 1, 23, 0});
    const auto take_lock = encode(ClientMsg{ClientRequest{1, req::TakeLock{}}});
    REQUIRE(take_lock == std::vector<std::uint8_t>{1, 1, 22});
    // it needs the lock of the editor like SetPanel
    REQUIRE(needs_editor(req::SetPanels{}));
    // the items keep their order and the "no placement" of a node taken off the panel
    const req::SetPanels sp{
        {{NodeId{7}, PanelPlacement{{10, 20}, {30, 40}}}, {NodeId{3}, std::nullopt}}};
    const auto back = decode_client(encode(ClientMsg{ClientRequest{9, sp}}));
    REQUIRE(back.has_value());
    const auto &got = std::get<req::SetPanels>(std::get<ClientRequest>(*back).req);
    REQUIRE(got == sp);
}

TEST_CASE("X-41: options, chart series in f64 and f32, packed frames", "[proto]")
{
    const ClientMsg o = Options{true, true, false, 10.0f};
    REQUIRE(decode_client(encode(o)).value() == o);
    // the options come after the four v5 messages: their numbers hold
    REQUIRE(encode(o).front() == 4);

    SeriesUpdate u{NodeId{7}, false, -std::numeric_limits<double>::infinity(), {}};
    u.series.push_back(SeriesPoints{{86400.25, 86400.5, 86401.0}, {1.0, -2.5, 3.0}});
    u.series.push_back(SeriesPoints{});
    const ServerMsg wide = UiSeries{false, {u}};
    REQUIRE(decode_server(encode(wide)).value() == wide);
    // f32: x as offsets from x[0], so a day of engine time keeps its milliseconds
    const ServerMsg narrow = UiSeries{true, {u}};
    const auto back = std::get<UiSeries>(decode_server(encode(narrow)).value());
    REQUIRE(back.f32);
    REQUIRE(back.items.size() == 1);
    REQUIRE(back.items[0].series[0].x == u.series[0].x);
    REQUIRE(back.items[0].series[0].y == u.series[0].y);
    REQUIRE(back.items[0].series[1].x.empty());
    REQUIRE(encode(narrow).size() < encode(wide).size());

    const ServerMsg p = Packed{{1, 2, 3, 250}};
    REQUIRE(decode_server(encode(p)).value() == p);

    // a count larger than what follows fails cleanly
    auto bytes = encode(wide);
    bytes.resize(bytes.size() - 5);
    REQUIRE_FALSE(decode_server(bytes).has_value());
}
