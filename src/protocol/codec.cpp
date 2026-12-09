#include "hy/protocol/codec.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>

namespace hy::protocol {
namespace {

// ------------------------------------------------------------------ writer and reader

constexpr int max_depth = 128;

class Writer
{
public:
    static constexpr bool writing = true;

    /// The encoded message (the writer is spent).
    std::vector<std::uint8_t> take()
    {
        buf_.resize(len_);
        return std::move(buf_);
    }

    void byte(std::uint8_t b) { *room(1) = b; }
    void bytes(const void *p, std::size_t n)
    {
        if (n >= 4096) { // a block (samples, bytes): appended, not zero-filled first by room()
            const auto *c = static_cast<const std::uint8_t *>(p);
            buf_.resize(len_);
            buf_.insert(buf_.end(), c, c + n);
            len_ = buf_.size();
        } else if (n != 0) {
            std::memcpy(room(n), p, n);
        }
    }
    /// Floats as postcard has them: little-endian IEEE 754, back to back.
    template <class F>
    void floats(const F *p, std::size_t n)
    {
        if constexpr (std::endian::native == std::endian::little) {
            bytes(p, n * sizeof(F));
        } else {
            using Bits = std::conditional_t<sizeof(F) == 4, std::uint32_t, std::uint64_t>;
            for (std::size_t k = 0; k < n; ++k) {
                const Bits b = std::bit_cast<Bits>(p[k]);
                for (std::size_t i = 0; i < sizeof(Bits); ++i)
                    byte(static_cast<std::uint8_t>(b >> (8 * i)));
            }
        }
    }
    void varint(std::uint64_t v)
    {
        std::uint8_t *p = room(10); // the longest varint; what is not used is given back
        std::size_t n = 0;
        while (v >= 0x80) {
            p[n++] = static_cast<std::uint8_t>(v | 0x80);
            v >>= 7;
        }
        p[n++] = static_cast<std::uint8_t>(v);
        len_ -= 10 - n;
    }

private:
    /// n bytes at the end, written by the caller. One size check per call instead of the
    /// bookkeeping of vector::insert per string and push_back per byte.
    std::uint8_t *room(std::size_t n)
    {
        if (len_ + n > buf_.size())
            buf_.resize(std::max({len_ + n, buf_.size() * 2, std::size_t{4096}}));
        std::uint8_t *p = buf_.data() + len_;
        len_ += n;
        return p;
    }

    std::vector<std::uint8_t> buf_;
    std::size_t len_ = 0;
};

class Reader
{
public:
    static constexpr bool writing = false;
    explicit Reader(std::span<const std::uint8_t> in)
        : in_(in)
    {}

    bool ok() const noexcept { return error_.empty(); }
    const std::string &error() const noexcept { return error_; }
    std::size_t remaining() const noexcept { return in_.size() - pos_; }
    void fail(std::string message)
    {
        if (error_.empty())
            error_ = std::move(message);
    }
    std::uint8_t byte()
    {
        if (!ok())
            return 0;
        if (pos_ >= in_.size()) {
            fail("unexpected end of input");
            return 0;
        }
        return in_[pos_++];
    }
    /// n bytes, or an empty span after a failure.
    std::span<const std::uint8_t> bytes(std::size_t n)
    {
        if (!ok())
            return {};
        if (n > remaining()) {
            fail("unexpected end of input");
            return {};
        }
        const auto s = in_.subspan(pos_, n);
        pos_ += n;
        return s;
    }
    /// n floats into `out` (which has room for n); false after a failure.
    template <class F>
    bool floats(F *out, std::size_t n)
    {
        const auto s = bytes(n * sizeof(F));
        if (s.size() != n * sizeof(F))
            return false;
        if constexpr (std::endian::native == std::endian::little) {
            if (n != 0)
                std::memcpy(out, s.data(), s.size());
        } else {
            using Bits = std::conditional_t<sizeof(F) == 4, std::uint32_t, std::uint64_t>;
            for (std::size_t k = 0; k < n; ++k) {
                Bits b = 0;
                for (std::size_t i = 0; i < sizeof(Bits); ++i)
                    b |= static_cast<Bits>(s[k * sizeof(Bits) + i]) << (8 * i);
                out[k] = std::bit_cast<F>(b);
            }
        }
        return true;
    }
    std::uint64_t varint()
    {
        std::uint64_t v = 0;
        for (int i = 0; i < 10; ++i) {
            const std::uint8_t b = byte();
            if (!ok())
                return 0;
            if (i == 9 && b > 1) {
                fail("varint overflow");
                return 0;
            }
            v |= static_cast<std::uint64_t>(b & 0x7f) << (7 * i);
            if (!(b & 0x80))
                return v;
        }
        fail("varint overflow");
        return 0;
    }
    bool finished() const noexcept { return pos_ == in_.size(); }
    bool enter()
    {
        if (++depth_ > max_depth) {
            fail("nesting too deep");
            return false;
        }
        return true;
    }
    void leave() { --depth_; }

private:
    std::span<const std::uint8_t> in_;
    std::size_t pos_ = 0;
    std::string error_;
    int depth_ = 0;
};

bool valid_utf8(std::span<const std::uint8_t> s)
{
    std::size_t i = 0;
    while (i < s.size()) {
        const std::uint8_t c = s[i];
        std::size_t n = 0;
        std::uint32_t cp = 0;
        std::uint32_t min = 0;
        if (c < 0x80) {
            ++i;
            continue;
        } else if ((c & 0xE0) == 0xC0) {
            n = 1, cp = c & 0x1F, min = 0x80;
        } else if ((c & 0xF0) == 0xE0) {
            n = 2, cp = c & 0x0F, min = 0x800;
        } else if ((c & 0xF8) == 0xF0) {
            n = 3, cp = c & 0x07, min = 0x10000;
        } else {
            return false;
        }
        if (i + n >= s.size())
            return false;
        for (std::size_t k = 1; k <= n; ++k) {
            if ((s[i + k] & 0xC0) != 0x80)
                return false;
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n + 1;
    }
    return true;
}

// ------------------------------------------------------------------ generic io

template <class Ar, class T>
void io(Ar &ar, T &v);

void put_value(Writer &w, const Value &v);
Value get_value(Reader &r);

/// The number of variants of an enum read from the wire (a number past it is an error).
template <class E>
constexpr std::uint32_t enum_count = 0;
template <>
constexpr std::uint32_t enum_count<Role> = 2;
template <>
constexpr std::uint32_t enum_count<PortType> = 18;
template <>
constexpr std::uint32_t enum_count<PixelFormat> = 6;

template <class T>
struct is_optional : std::false_type
{};
template <class T>
struct is_optional<std::optional<T>> : std::true_type
{};
template <class T>
struct is_vector : std::false_type
{};
template <class T>
struct is_vector<std::vector<T>> : std::true_type
{};
template <class T>
struct is_std_array : std::false_type
{};
template <class T, std::size_t N>
struct is_std_array<std::array<T, N>> : std::true_type
{};
template <class T>
struct is_pair : std::false_type
{};
template <class A, class B>
struct is_pair<std::pair<A, B>> : std::true_type
{};
template <class T>
struct is_map : std::false_type
{};
template <class K, class V, class C, class A>
struct is_map<std::map<K, V, C, A>> : std::true_type
{};
template <class T>
struct is_variant : std::false_type
{};
template <class... Ts>
struct is_variant<std::variant<Ts...>> : std::true_type
{};

// `io_fields` overloads: one per struct, in wire order. T is deduced const when writing.
#define HY_FIELDS(Type)                                                                            \
    template <class Ar, class T>                                                                   \
        requires std::same_as<std::remove_const_t<T>, Type>                                        \
    void io_fields([[maybe_unused]] Ar &ar, [[maybe_unused]] T &v)

HY_FIELDS(NodeId)
{
    io(ar, v.v);
}
HY_FIELDS(PortRef)
{
    io(ar, v.node), io(ar, v.port);
}
HY_FIELDS(PanelPlacement)
{
    io(ar, v.pos), io(ar, v.size);
}
HY_FIELDS(Connection)
{
    io(ar, v.from), io(ar, v.to), io(ar, v.order);
}
HY_FIELDS(PortSpec)
{
    io(ar, v.name), io(ar, v.ty), io(ar, v.hot), io(ar, v.description);
}
HY_FIELDS(Ports)
{
    io(ar, v.inlets), io(ar, v.outlets);
}
HY_FIELDS(NodeDoc)
{
    io(ar, v.name), io(ar, v.aliases), io(ar, v.category), io(ar, v.description), io(ar, v.args);
}
HY_FIELDS(Timestamp)
{
    io(ar, v.ns_since_epoch);
}
HY_FIELDS(Hello)
{
    io(ar, v.protocol), io(ar, v.client), io(ar, v.token), io(ar, v.role);
}
HY_FIELDS(ClientRequest)
{
    io(ar, v.id), io(ar, v.req);
}
HY_FIELDS(Subscribe)
{
    io(ar, v.sub), io(ar, v.outlet), io(ar, v.max_rate_hz);
}
HY_FIELDS(Unsubscribe)
{
    io(ar, v.sub);
}
HY_FIELDS(req::CreateNode)
{
    io(ar, v.text), io(ar, v.pos);
}
HY_FIELDS(req::SetText)
{
    io(ar, v.node), io(ar, v.text);
}
HY_FIELDS(req::DeleteNodes)
{
    io(ar, v.nodes);
}
HY_FIELDS(req::MoveNodes)
{
    io(ar, v.moves);
}
HY_FIELDS(req::Connect)
{
    io(ar, v.from), io(ar, v.to);
}
HY_FIELDS(req::Disconnect)
{
    io(ar, v.from), io(ar, v.to);
}
HY_FIELDS(req::Reorder)
{
    io(ar, v.from), io(ar, v.to), io(ar, v.index);
}
HY_FIELDS(req::SetAttr)
{
    io(ar, v.node), io(ar, v.name), io(ar, v.value);
}
HY_FIELDS(req::SetPanel)
{
    io(ar, v.node), io(ar, v.panel);
}
HY_FIELDS(req::SetPanels)
{
    io(ar, v.items);
}
HY_FIELDS(req::Paste)
{
    io(ar, v.fragment), io(ar, v.offset);
}
HY_FIELDS(req::Encapsulate)
{
    io(ar, v.nodes);
}
HY_FIELDS(req::Undo) {}
HY_FIELDS(req::Redo) {}
HY_FIELDS(req::New) {}
HY_FIELDS(req::Open)
{
    io(ar, v.path);
}
HY_FIELDS(req::EnterSub)
{
    io(ar, v.node);
}
HY_FIELDS(req::ExitSub) {}
HY_FIELDS(req::Save)
{
    io(ar, v.path);
}
HY_FIELDS(req::SendValue)
{
    io(ar, v.to), io(ar, v.value);
}
HY_FIELDS(req::WidgetInput)
{
    io(ar, v.node), io(ar, v.value);
}
HY_FIELDS(req::Copy)
{
    io(ar, v.nodes);
}
HY_FIELDS(req::ListFiles)
{
    io(ar, v.dir);
}
HY_FIELDS(req::TakeLock) {}
HY_FIELDS(req::ListChoices)
{
    io(ar, v.type);
}
HY_FIELDS(req::ReadPatch)
{
    io(ar, v.path);
}
HY_FIELDS(req::ListDir)
{
    io(ar, v.dir);
}
HY_FIELDS(req::ListPlaces) {}
HY_FIELDS(req::LspSend)
{
    io(ar, v.body);
}
HY_FIELDS(EngineSettings)
{
    io(ar, v.python_venv), io(ar, v.python_timeout_ms), io(ar, v.lsp_command), io(ar, v.lib_dirs);
}
HY_FIELDS(req::GetEngineSettings) {}
HY_FIELDS(req::ExportData)
{
    io(ar, v.node);
}
HY_FIELDS(res::NodeData)
{
    io(ar, v.node), io(ar, v.wall_base_ns), io(ar, v.data);
}
HY_FIELDS(req::SendAndSet)
{
    io(ar, v.to), io(ar, v.value), io(ar, v.text);
}
HY_FIELDS(req::SetEngineSettings)
{
    io(ar, v.settings);
}
HY_FIELDS(req::ListPresets) {}
HY_FIELDS(req::StorePreset)
{
    io(ar, v.name);
}
HY_FIELDS(req::RecallPreset)
{
    io(ar, v.name);
}
HY_FIELDS(req::DeletePreset)
{
    io(ar, v.name);
}
HY_FIELDS(req::ReadFile)
{
    io(ar, v.path);
}
HY_FIELDS(req::WriteFile)
{
    io(ar, v.path), io(ar, v.data), io(ar, v.overwrite);
}
HY_FIELDS(req::MakeDir)
{
    io(ar, v.path);
}
HY_FIELDS(res::FileData)
{
    io(ar, v.path), io(ar, v.data);
}
HY_FIELDS(res::Presets)
{
    io(ar, v.names);
}
HY_FIELDS(LspMessage)
{
    io(ar, v.body);
}
HY_FIELDS(Choice)
{
    io(ar, v.value), io(ar, v.label);
}
HY_FIELDS(ParamChoices)
{
    io(ar, v.param), io(ar, v.items);
}
HY_FIELDS(FileEntry)
{
    io(ar, v.name), io(ar, v.is_dir);
}
HY_FIELDS(res::Ok) {}
HY_FIELDS(res::Error)
{
    io(ar, v.message);
}
HY_FIELDS(res::Created)
{
    io(ar, v.node);
}
HY_FIELDS(res::Pasted)
{
    io(ar, v.nodes);
}
HY_FIELDS(res::Fragment)
{
    io(ar, v.json);
}
HY_FIELDS(res::Files)
{
    io(ar, v.dir), io(ar, v.entries);
}
HY_FIELDS(res::Choices)
{
    io(ar, v.type), io(ar, v.params);
}
HY_FIELDS(res::PatchText)
{
    io(ar, v.path), io(ar, v.json);
}
HY_FIELDS(res::DirEntry)
{
    io(ar, v.name), io(ar, v.is_dir), io(ar, v.size), io(ar, v.modified);
}
HY_FIELDS(res::Dir)
{
    io(ar, v.dir), io(ar, v.entries);
}
HY_FIELDS(res::Place)
{
    io(ar, v.section), io(ar, v.name), io(ar, v.path);
}
HY_FIELDS(res::Places)
{
    io(ar, v.root), io(ar, v.places);
}
HY_FIELDS(res::EngineSettings)
{
    io(ar, v.settings), io(ar, v.file), io(ar, v.python), io(ar, v.venv), io(ar, v.venv_from),
        io(ar, v.lsp), io(ar, v.restart), io(ar, v.notes);
}
HY_FIELDS(DocInfo)
{
    io(ar, v.path), io(ar, v.name), io(ar, v.dirty), io(ar, v.can_undo), io(ar, v.can_redo);
}
HY_FIELDS(NodeView)
{
    io(ar, v.id), io(ar, v.ty), io(ar, v.text), io(ar, v.pos), io(ar, v.ports), io(ar, v.error),
        io(ar, v.status), io(ar, v.args), io(ar, v.attrs), io(ar, v.widget), io(ar, v.panel);
}
HY_FIELDS(ScopeStep)
{
    io(ar, v.node), io(ar, v.name);
}
HY_FIELDS(Snapshot)
{
    io(ar, v.revision), io(ar, v.doc), io(ar, v.scope), io(ar, v.nodes), io(ar, v.connections);
}
HY_FIELDS(Diff)
{
    io(ar, v.revision), io(ar, v.doc), io(ar, v.upserted), io(ar, v.removed), io(ar, v.connections);
}
HY_FIELDS(Welcome)
{
    io(ar, v.engine_version), io(ar, v.session), io(ar, v.role), io(ar, v.editor),
        io(ar, v.node_types), io(ar, v.snapshot), io(ar, v.ui_states), io(ar, v.viewers_control);
}
HY_FIELDS(Rejected)
{
    io(ar, v.reason);
}
HY_FIELDS(Reply)
{
    io(ar, v.id), io(ar, v.result);
}
HY_FIELDS(Values)
{
    io(ar, v.items);
}
HY_FIELDS(Log)
{
    io(ar, v.node), io(ar, v.text);
}
HY_FIELDS(NodeStatus)
{
    io(ar, v.node), io(ar, v.error);
}
HY_FIELDS(NodeInfo)
{
    io(ar, v.node), io(ar, v.status);
}
HY_FIELDS(UiStates)
{
    io(ar, v.items);
}
HY_FIELDS(NodeTypes)
{
    io(ar, v.items);
}
HY_FIELDS(Options)
{
    io(ar, v.series), io(ar, v.f32), io(ar, v.compress), io(ar, v.max_rate_hz);
}
HY_FIELDS(Packed)
{
    io(ar, v.zlib);
}

/// X-41: x[0], then x as offsets from it and y, each f32 or f64.
template <class F>
void put_points(Writer &w, const SeriesPoints &s)
{
    const std::size_t n = std::min(s.x.size(), s.y.size());
    w.varint(n);
    if (n == 0)
        return;
    const double x0 = s.x[0];
    w.floats(&x0, 1);
    std::vector<F> buf(n);
    for (std::size_t i = 0; i < n; ++i)
        buf[i] = static_cast<F>(s.x[i] - x0);
    w.floats(buf.data(), n);
    for (std::size_t i = 0; i < n; ++i)
        buf[i] = static_cast<F>(s.y[i]);
    w.floats(buf.data(), n);
}

template <class F>
void get_points(Reader &r, SeriesPoints &s)
{
    const std::uint64_t n = r.varint();
    if (!r.ok())
        return;
    if (n > r.remaining() / (2 * sizeof(F))) {
        r.fail("length exceeds the remaining input");
        return;
    }
    if (n == 0)
        return;
    double x0 = 0;
    std::vector<F> buf(static_cast<std::size_t>(n));
    if (!r.floats(&x0, 1) || !r.floats(buf.data(), buf.size()))
        return;
    s.x.resize(buf.size());
    for (std::size_t i = 0; i < buf.size(); ++i)
        s.x[i] = x0 + static_cast<double>(buf[i]);
    if (!r.floats(buf.data(), buf.size()))
        return;
    s.y.assign(buf.begin(), buf.end());
}

template <class Ar, class T>
    requires std::same_as<std::remove_const_t<T>, UiSeries>
void io_fields(Ar &ar, T &v)
{
    io(ar, v.f32);
    if constexpr (Ar::writing) {
        ar.varint(v.items.size());
        for (const SeriesUpdate &u : v.items) {
            io(ar, u.node), io(ar, u.reset), io(ar, u.keep_from);
            ar.varint(u.series.size());
            for (const SeriesPoints &s : u.series) {
                if (v.f32)
                    put_points<float>(ar, s);
                else
                    put_points<double>(ar, s);
            }
        }
    } else {
        const std::uint64_t n = ar.varint();
        if (n > ar.remaining()) {
            ar.fail("length exceeds the remaining input");
            return;
        }
        v.items.clear();
        for (std::uint64_t i = 0; i < n && ar.ok(); ++i) {
            SeriesUpdate u;
            io(ar, u.node), io(ar, u.reset), io(ar, u.keep_from);
            const std::uint64_t k = ar.varint();
            if (k > ar.remaining()) {
                ar.fail("length exceeds the remaining input");
                return;
            }
            u.series.resize(static_cast<std::size_t>(k));
            for (SeriesPoints &s : u.series) {
                if (v.f32)
                    get_points<float>(ar, s);
                else
                    get_points<double>(ar, s);
            }
            v.items.push_back(std::move(u));
        }
    }
}
HY_FIELDS(Lock)
{
    io(ar, v.editor), io(ar, v.you);
}

#undef HY_FIELDS

template <class V, std::size_t I = 0>
void read_alternative(Reader &ar, V &v, std::uint64_t index)
{
    if (I == index) {
        v.template emplace<I>();
        io(ar, std::get<I>(v));
        return;
    }
    if constexpr (I + 1 < std::variant_size_v<V>)
        read_alternative<V, I + 1>(ar, v, index);
    else
        ar.fail("variant number out of range");
}

template <class Ar, class T>
void io(Ar &ar, T &v)
{
    using U = std::remove_const_t<T>;
    if constexpr (std::same_as<U, bool>) {
        if constexpr (Ar::writing) {
            ar.byte(v ? 1 : 0);
        } else {
            const std::uint8_t b = ar.byte();
            if (b > 1)
                ar.fail("invalid bool");
            v = b == 1;
        }
    } else if constexpr (std::same_as<U, std::uint8_t>) {
        if constexpr (Ar::writing)
            ar.byte(v);
        else
            v = ar.byte();
    } else if constexpr (std::unsigned_integral<U>) {
        if constexpr (Ar::writing) {
            ar.varint(v);
        } else {
            const std::uint64_t x = ar.varint();
            if (x > std::numeric_limits<U>::max())
                ar.fail("integer out of range");
            v = static_cast<U>(x);
        }
    } else if constexpr (std::signed_integral<U>) {
        if constexpr (Ar::writing) {
            const auto x = static_cast<std::int64_t>(v);
            ar.varint(static_cast<std::uint64_t>((x << 1) ^ (x >> 63)));
        } else {
            const std::uint64_t z = ar.varint();
            const auto x = static_cast<std::int64_t>((z >> 1) ^ (~(z & 1) + 1));
            if (x < std::numeric_limits<U>::min() || x > std::numeric_limits<U>::max())
                ar.fail("integer out of range");
            v = static_cast<U>(x);
        }
    } else if constexpr (std::floating_point<U>) {
        if constexpr (Ar::writing) {
            ar.floats(&v, 1);
        } else if (!ar.floats(&v, 1)) {
            v = 0; // what a short read gave before: no bytes, zero bits
        }
    } else if constexpr (std::is_enum_v<U>) {
        if constexpr (Ar::writing) {
            ar.varint(static_cast<std::uint64_t>(v));
        } else {
            const std::uint64_t x = ar.varint();
            if (x >= enum_count<U>)
                ar.fail("variant number out of range");
            v = static_cast<U>(x);
        }
    } else if constexpr (std::same_as<U, Value>) {
        if constexpr (Ar::writing)
            put_value(ar, v);
        else
            v = get_value(ar);
    } else if constexpr (std::same_as<U, std::string>) {
        if constexpr (Ar::writing) {
            ar.varint(v.size());
            ar.bytes(v.data(), v.size());
        } else {
            const std::uint64_t n = ar.varint();
            if (n > ar.remaining()) {
                ar.fail("length exceeds the remaining input");
                return;
            }
            const auto s = ar.bytes(static_cast<std::size_t>(n));
            if (!valid_utf8(s))
                ar.fail("invalid UTF-8");
            v.assign(reinterpret_cast<const char *>(s.data()), s.size());
        }
    } else if constexpr (std::same_as<U, Symbol>) {
        if constexpr (Ar::writing) {
            const std::string_view s = v.view();
            ar.varint(s.size());
            ar.bytes(s.data(), s.size());
        } else {
            std::string s;
            io(ar, s);
            v = ar.ok() ? Symbol::intern(s) : Symbol();
        }
    } else if constexpr (is_optional<U>::value) {
        if constexpr (Ar::writing) {
            ar.byte(v ? 1 : 0);
            if (v)
                io(ar, *v);
        } else {
            const std::uint8_t tag = ar.byte();
            if (tag > 1)
                ar.fail("invalid option tag");
            if (tag == 1 && ar.ok()) {
                v.emplace();
                io(ar, *v);
            } else {
                v.reset();
            }
        }
    } else if constexpr (is_vector<U>::value) {
        if constexpr (Ar::writing) {
            ar.varint(v.size());
            if constexpr (std::same_as<typename U::value_type, std::uint8_t>)
                ar.bytes(v.data(), v.size());
            else if constexpr (std::floating_point<typename U::value_type>)
                ar.floats(v.data(), v.size()); // samples of arrays and waveforms: one block
            else
                for (auto &x : v)
                    io(ar, x);
        } else {
            const std::uint64_t n = ar.varint();
            if (n > ar.remaining()) {
                ar.fail("length exceeds the remaining input");
                return;
            }
            v.clear();
            if constexpr (std::same_as<typename U::value_type, std::uint8_t>) {
                const auto s = ar.bytes(static_cast<std::size_t>(n));
                v.assign(s.begin(), s.end());
            } else if constexpr (std::floating_point<typename U::value_type>) {
                // n <= remaining was checked; the bytes for n floats may still be missing
                using F = typename U::value_type;
                const auto count = static_cast<std::size_t>(n);
                if (count * sizeof(F) > ar.remaining()) {
                    ar.fail("unexpected end of input");
                    return;
                }
                v.resize(count);
                ar.floats(v.data(), count);
            } else {
                v.reserve(static_cast<std::size_t>(n));
                for (std::uint64_t i = 0; i < n && ar.ok(); ++i) {
                    v.emplace_back();
                    io(ar, v.back());
                }
            }
        }
    } else if constexpr (is_std_array<U>::value) {
        for (auto &x : v)
            io(ar, x);
    } else if constexpr (is_pair<U>::value) {
        io(ar, v.first);
        io(ar, v.second);
    } else if constexpr (is_map<U>::value) {
        if constexpr (Ar::writing) {
            ar.varint(v.size());
            for (auto &[k, x] : v) {
                io(ar, k);
                io(ar, x);
            }
        } else {
            const std::uint64_t n = ar.varint();
            if (n > ar.remaining()) {
                ar.fail("length exceeds the remaining input");
                return;
            }
            v.clear();
            for (std::uint64_t i = 0; i < n && ar.ok(); ++i) {
                typename U::key_type k{};
                typename U::mapped_type x{};
                io(ar, k);
                io(ar, x);
                v.emplace(std::move(k), std::move(x));
            }
        }
    } else if constexpr (is_variant<U>::value) {
        if constexpr (Ar::writing) {
            ar.varint(v.index());
            std::visit([&ar](auto &alt) { io(ar, alt); }, v);
        } else {
            const std::uint64_t index = ar.varint();
            if (ar.ok())
                read_alternative(ar, v, index);
        }
    } else {
        io_fields(ar, v);
    }
}

// ------------------------------------------------------------------ Value

template <class Vec>
Vec read_vec(Reader &r)
{
    Vec v;
    io(r, v);
    return v;
}

void put_array(Writer &w, const Array &a)
{
    w.varint(static_cast<std::uint64_t>(a.kind()));
    std::visit(
        [&w](const auto &vec) {
            if constexpr (std::same_as<std::decay_t<decltype(vec)>, BoolVec>)
                io(w, vec.v);
            else
                io(w, vec);
        },
        a.data());
}

Array get_array(Reader &r)
{
    const std::uint64_t kind = r.varint();
    switch (kind) {
    case 0:
        return Array::f64(read_vec<std::vector<double>>(r));
    case 1:
        return Array::f32(read_vec<std::vector<float>>(r));
    case 2:
        return Array::i64(read_vec<std::vector<std::int64_t>>(r));
    case 3:
        return Array::u8(read_vec<std::vector<std::uint8_t>>(r));
    case 4: {
        auto bytes = read_vec<std::vector<std::uint8_t>>(r);
        if (std::ranges::any_of(bytes, [](std::uint8_t b) { return b > 1; }))
            r.fail("invalid bool");
        return Array::boolean(std::move(bytes));
    }
    default:
        r.fail("variant number out of range");
        return Array::f64({});
    }
}

const std::vector<std::uint8_t> &bytes_of(const BytesPtr &p)
{
    static const std::vector<std::uint8_t> empty;
    return p ? *p : empty;
}

void put_value(Writer &w, const Value &v)
{
    w.varint(v.index());
    switch (v.index()) {
    case 0:
        break;
    case 1:
        io(w, *v.get_if<bool>());
        break;
    case 2:
        io(w, *v.get_if<std::int64_t>());
        break;
    case 3:
        io(w, *v.get_if<double>());
        break;
    case 4: {
        const Quantity &q = *v.get_if<Quantity>();
        io(w, q.value);
        io(w, q.unit);
        break;
    }
    case 5:
        io(w, *v.get_if<Symbol>());
        break;
    case 6: {
        const std::string &s = **v.get_if<StringPtr>();
        io(w, s);
        break;
    }
    case 7: {
        const auto &list = **v.get_if<ListPtr>();
        w.varint(list.size());
        for (const Value &x : list)
            put_value(w, x);
        break;
    }
    case 8: {
        const auto &dict = **v.get_if<DictPtr>();
        w.varint(dict.size());
        for (const auto &[k, x] : dict) {
            io(w, k);
            put_value(w, x);
        }
        break;
    }
    case 9:
        put_array(w, *v.get_if<Array>());
        break;
    case 10: {
        const Waveform &wf = **v.get_if<WaveformPtr>();
        io(w, wf.t0);
        io(w, wf.dt);
        io(w, wf.unit);
        put_array(w, wf.samples);
        break;
    }
    case 11: {
        const Digital &d = **v.get_if<DigitalPtr>();
        io(w, d.t0);
        io(w, d.samplerate);
        io(w, d.channels);
        io(w, d.unit_size);
        io(w, bytes_of(d.data));
        w.byte(d.annotations ? 1 : 0);
        if (d.annotations) {
            const auto &list = *d.annotations;
            w.varint(list ? list->size() : 0);
            if (list) {
                for (const Annotation &a : *list) {
                    io(w, a.start);
                    io(w, a.end);
                    io(w, a.decoder);
                    io(w, a.row);
                    io(w, a.text);
                }
            }
        }
        break;
    }
    case 12: {
        const Image &im = **v.get_if<ImagePtr>();
        io(w, im.width);
        io(w, im.height);
        io(w, im.stride);
        io(w, im.format);
        io(w, im.timestamp);
        io(w, im.frame);
        io(w, bytes_of(im.data));
        break;
    }
    case 13:
        io(w, bytes_of(*v.get_if<BytesPtr>()));
        break;
    case 14:
        io(w, *v.get_if<Timestamp>());
        break;
    case 15: {
        const ErrorValue &e = **v.get_if<ErrorPtr>();
        io(w, e.message);
        io(w, e.source);
        break;
    }
    default:
        break;
    }
}

Value get_value_inner(Reader &r)
{
    const std::uint64_t index = r.varint();
    switch (index) {
    case 0:
        return Value::bang();
    case 1: {
        bool b = false;
        io(r, b);
        return Value::from(b);
    }
    case 2: {
        std::int64_t i = 0;
        io(r, i);
        return Value::from(i);
    }
    case 3: {
        double d = 0;
        io(r, d);
        return Value::from(d);
    }
    case 4: {
        double d = 0;
        Symbol u;
        io(r, d);
        io(r, u);
        return Value::quantity(d, u);
    }
    case 5: {
        Symbol s;
        io(r, s);
        return Value::from(s);
    }
    case 6: {
        std::string s;
        io(r, s);
        return Value::string(s);
    }
    case 7: {
        std::vector<Value> items;
        const std::uint64_t n = r.varint();
        if (n > r.remaining()) {
            r.fail("length exceeds the remaining input");
            return Value::bang();
        }
        for (std::uint64_t i = 0; i < n && r.ok(); ++i)
            items.push_back(get_value(r));
        return Value::list(std::move(items));
    }
    case 8: {
        std::map<Symbol, Value> m;
        const std::uint64_t n = r.varint();
        if (n > r.remaining()) {
            r.fail("length exceeds the remaining input");
            return Value::bang();
        }
        for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
            Symbol k;
            io(r, k);
            Value x = get_value(r);
            m.emplace(k, std::move(x));
        }
        return Value::dict(std::move(m));
    }
    case 9:
        return Value::array(get_array(r));
    case 10: {
        Timestamp t0;
        double dt = 0;
        std::optional<Symbol> unit;
        io(r, t0);
        io(r, dt);
        io(r, unit);
        Array samples = get_array(r);
        return Value::waveform(Waveform{t0, dt, unit, std::move(samples)});
    }
    case 11: {
        Digital d;
        io(r, d.t0);
        io(r, d.samplerate);
        io(r, d.channels);
        io(r, d.unit_size);
        d.data = std::make_shared<const std::vector<std::uint8_t>>(
            read_vec<std::vector<std::uint8_t>>(r));
        const std::uint8_t tag = r.byte();
        if (tag > 1)
            r.fail("invalid option tag");
        if (tag == 1 && r.ok()) {
            const std::uint64_t n = r.varint();
            if (n > r.remaining()) {
                r.fail("length exceeds the remaining input");
                return Value::bang();
            }
            std::vector<Annotation> list;
            for (std::uint64_t i = 0; i < n && r.ok(); ++i) {
                Annotation a;
                io(r, a.start);
                io(r, a.end);
                io(r, a.decoder);
                io(r, a.row);
                io(r, a.text);
                list.push_back(std::move(a));
            }
            d.annotations = std::make_shared<const std::vector<Annotation>>(std::move(list));
        }
        return Value::digital(std::move(d));
    }
    case 12: {
        Image im;
        io(r, im.width);
        io(r, im.height);
        io(r, im.stride);
        io(r, im.format);
        io(r, im.timestamp);
        io(r, im.frame);
        im.data = std::make_shared<const std::vector<std::uint8_t>>(
            read_vec<std::vector<std::uint8_t>>(r));
        return Value::image(std::move(im));
    }
    case 13:
        return Value::bytes(read_vec<std::vector<std::uint8_t>>(r));
    case 14: {
        Timestamp t;
        io(r, t);
        return Value::timestamp(t);
    }
    case 15: {
        std::string message;
        std::optional<Symbol> source;
        io(r, message);
        io(r, source);
        return Value::error(message, source);
    }
    default:
        r.fail("variant number out of range");
        return Value::bang();
    }
}

Value get_value(Reader &r)
{
    if (!r.enter())
        return Value::bang();
    Value v = get_value_inner(r);
    r.leave();
    return v;
}

template <class T>
std::vector<std::uint8_t> enc(const T &m)
{
    Writer w;
    io(w, m);
    return w.take();
}

template <class T>
std::expected<T, DecodeError> dec(std::span<const std::uint8_t> bytes)
{
    Reader r(bytes);
    T m{};
    io(r, m);
    if (!r.ok())
        return std::unexpected(DecodeError{r.error()});
    if (!r.finished())
        return std::unexpected(DecodeError{"trailing bytes after the message"});
    return m;
}

} // namespace

bool needs_editor(const Request &r) noexcept
{
    return !(
        std::holds_alternative<req::Copy>(r) || std::holds_alternative<req::ListFiles>(r) ||
        std::holds_alternative<req::ListChoices>(r) || std::holds_alternative<req::ReadPatch>(r) ||
        std::holds_alternative<req::ListDir>(r) || std::holds_alternative<req::ListPlaces>(r) ||
        std::holds_alternative<req::GetEngineSettings>(r) ||
        std::holds_alternative<req::ExportData>(r) || std::holds_alternative<req::TakeLock>(r) ||
        std::holds_alternative<req::WidgetInput>(r) ||
        std::holds_alternative<req::ListPresets>(r) ||
        std::holds_alternative<req::RecallPreset>(r));
}

std::vector<std::uint8_t> encode(const ClientMsg &m)
{
    return enc(m);
}
std::vector<std::uint8_t> encode(const ServerMsg &m)
{
    return enc(m);
}
std::vector<std::uint8_t> encode(const Value &v)
{
    return enc(v);
}

std::expected<ClientMsg, DecodeError> decode_client(std::span<const std::uint8_t> bytes)
{
    return dec<ClientMsg>(bytes);
}
std::expected<ServerMsg, DecodeError> decode_server(std::span<const std::uint8_t> bytes)
{
    return dec<ServerMsg>(bytes);
}
std::expected<Value, DecodeError> decode_value(std::span<const std::uint8_t> bytes)
{
    return dec<Value>(bytes);
}

} // namespace hy::protocol
