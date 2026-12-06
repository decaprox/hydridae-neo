// What a running engine keeps for its next start (X-46): the saved session file, and the hub's
// side of saving and resuming one.
#include <cstdio>
#include <fstream>
#include <sstream>

#include <fcntl.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "hy/core/json.hpp"
#include "hy/hub/hub.hpp"

namespace hy::hub {

namespace fs = std::filesystem;
using J = nlohmann::json;

namespace {
constexpr std::string_view session_format = "hydridae.session";
}

std::string to_json(const SavedSession &s)
{
    J j = {
        {"format", session_format}, {"boot", s.boot},   {"path", s.path ? J(*s.path) : J(nullptr)},
        {"dirty", s.dirty},         {"patch", s.patch}, {"widgets", J::array()}};
    for (const PresetValue &w : s.widgets) {
        auto v = value_to_json_text(w.value);
        if (!v)
            continue; // not light: not kept
        J path = J::array();
        for (const NodeId id : w.path)
            path.push_back(id.v);
        j["widgets"].push_back({{"node", std::move(path)}, {"value", J::parse(*v)}});
    }
    return j.dump(1) + "\n";
}

std::expected<SavedSession, std::string> parse_saved_session(std::string_view text)
{
    try {
        const J j = J::parse(text);
        if (!j.is_object() || j.value("format", std::string()) != session_format)
            return std::unexpected("not a saved session");
        SavedSession s;
        s.boot = j.value("boot", std::string());
        if (j.contains("path") && j["path"].is_string())
            s.path = j["path"].get<std::string>();
        s.dirty = j.value("dirty", false);
        s.patch = j.value("patch", std::string());
        if (const auto it = j.find("widgets"); it != j.end() && it->is_array())
            for (const J &w : *it) {
                PresetValue pv;
                for (const J &id : w.at("node"))
                    pv.path.push_back(NodeId{id.get<std::uint32_t>()});
                auto v = value_from_json_text(w.at("value").dump());
                if (!v || pv.path.empty())
                    continue;
                pv.value = std::move(*v);
                s.widgets.push_back(std::move(pv));
            }
        return s;
    } catch (const J::exception &e) {
        return std::unexpected(std::string("saved session: ") + e.what());
    }
}

std::string kernel_boot_id()
{
    std::ifstream in("/proc/sys/kernel/random/boot_id");
    std::string id;
    std::getline(in, id);
    return id;
}

bool write_file_atomically(const fs::path &path, std::string_view text)
{
    std::error_code ec;
    if (path.has_parent_path())
        fs::create_directories(path.parent_path(), ec);
    const fs::path tmp = path.string() + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    std::size_t done = 0;
    while (done < text.size()) {
        const auto n = ::write(fd, text.data() + done, text.size() - done);
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    const bool synced = ::fsync(fd) == 0;
    ::close(fd);
    if (!synced || std::rename(tmp.c_str(), path.c_str()) != 0)
        return false;
    // the rename itself on the disk
    if (const int dfd = ::open(path.parent_path().empty() ? "." : path.parent_path().c_str(),
                               O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        dfd >= 0) {
        ::fsync(dfd);
        ::close(dfd);
    }
    return true;
}

SavedSession Hub::save_session(Engine &e, std::string boot) const
{
    SavedSession s;
    s.boot = std::move(boot);
    s.path = path_;
    s.dirty = dirty_;
    if (auto text = e.patch().to_json_string())
        s.patch = std::move(*text);
    s.widgets = e.preset_values();
    return s;
}

std::expected<std::vector<std::string>, std::string> Hub::resume(Engine &e, const SavedSession &s,
                                                                 bool widgets)
{
    std::string text = s.patch;
    if (!s.dirty && s.path) { // saved: the file as it is now
        auto full = resolve(*s.path);
        std::ifstream in(full ? *full : fs::path(), std::ios::binary);
        if (!in)
            return std::unexpected(*s.path + ": cannot read");
        std::ostringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    }
    auto patch = Patch::from_json_str(text);
    if (!patch)
        return std::unexpected(patch.error().message);
    auto problems = e.load(std::move(*patch)).problems;
    reset_document(e, s.path);
    dirty_ = s.dirty;
    if (widgets)
        e.recall(Preset{"", s.widgets}, false);
    return problems;
}

} // namespace hy::hub
