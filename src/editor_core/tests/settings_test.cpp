#include <filesystem>
#include <fstream>

#include "catch_amalgamated.hpp"
#include "hy/editor_core/settings.hpp"

using namespace hy::editor;
namespace fs = std::filesystem;

TEST_CASE("settings round trip with the keys in the documented order", "[settings]")
{
    const fs::path dir = fs::temp_directory_path() / "hy-settings-test";
    fs::remove_all(dir);
    const fs::path file = dir / "sub" / "editor.json";
    Settings s;
    s.addr = "10.0.0.5:7477";
    s.name = "lab";
    s.want_edit = false;
    s.recent = {"a:1", "b:2"};
    s.theme = "Light";
    s.scale = 1.25;
    REQUIRE(s.save(file));
    const Settings back = Settings::load(file);
    REQUIRE(back.addr == s.addr);
    REQUIRE(back.name == "lab");
    REQUIRE_FALSE(back.want_edit);
    REQUIRE(back.recent == s.recent);
    REQUIRE(back.theme == "Light");
    REQUIRE(back.scale == 1.25);
    std::ifstream in(file);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    REQUIRE(text.find("\"addr\"") < text.find("\"name\""));
    REQUIRE(text.find("\"recent\"") < text.find("\"theme\""));
    REQUIRE(text.find("\"theme\"") < text.find("\"scale\""));
    fs::remove_all(dir);
}

TEST_CASE("a missing or broken file gives the defaults, silently", "[settings]")
{
    const fs::path dir = fs::temp_directory_path() / "hy-settings-test2";
    fs::create_directories(dir);
    REQUIRE(Settings::load(dir / "none.json").addr == "127.0.0.1:7477");
    std::ofstream(dir / "bad.json") << "{ not json";
    REQUIRE(Settings::load(dir / "bad.json").theme == "Dark");
    std::ofstream(dir / "arr.json") << "[1,2]";
    REQUIRE(Settings::load(dir / "arr.json").scale == 1.0);
    // unknown or wrongly typed keys are ignored, the others kept
    std::ofstream(dir / "mixed.json") << R"({"addr": 5, "theme": "System", "extra": true})";
    const Settings m = Settings::load(dir / "mixed.json");
    REQUIRE(m.addr == "127.0.0.1:7477");
    REQUIRE(m.theme == "System");
    fs::remove_all(dir);
}

TEST_CASE("recent addresses: newest first, no duplicates, at most eight", "[settings]")
{
    Settings s;
    for (int i = 0; i < 10; ++i)
        s.remember("h" + std::to_string(i) + ":1");
    REQUIRE(s.recent.size() == 8);
    REQUIRE(s.recent.front() == "h9:1");
    s.remember("h5:1");
    REQUIRE(s.recent.front() == "h5:1");
    REQUIRE(std::count(s.recent.begin(), s.recent.end(), "h5:1") == 1);
    REQUIRE(Settings{}.client_name().size() > 0);
}

TEST_CASE("the default path honours XDG_CONFIG_HOME only when absolute", "[settings]")
{
    setenv("XDG_CONFIG_HOME", "/tmp/xdg", 1);
    REQUIRE(Settings::default_path() == fs::path("/tmp/xdg/hydridae/editor.json"));
    setenv("XDG_CONFIG_HOME", "relative/dir", 1);
    REQUIRE(Settings::default_path().string().ends_with(".config/hydridae/editor.json"));
    unsetenv("XDG_CONFIG_HOME");
}

TEST_CASE("the layout of floating windows is a new optional key, written last", "[settings]")
{
    const fs::path dir = fs::temp_directory_path() / "hy-settings-layout";
    fs::remove_all(dir);
    const fs::path file = dir / "editor.json";
    // without windows the file has exactly the keys of the Rust editor
    Settings plain;
    REQUIRE(plain.save(file));
    {
        std::ifstream in(file);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        REQUIRE(text.find("layout") == std::string::npos);
    }
    Settings s;
    s.layout["palette"] = WindowLayout{true, 20, 50, 198, 400, true, false, true};
    s.layout["inspector"] = WindowLayout{}; // never moved: no rectangle
    s.layout["log"] = WindowLayout{false, 0, 0, 0, 0, false, true, false};
    REQUIRE(s.save(file));
    std::ifstream in(file);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    REQUIRE(text.find("\"scale\"") < text.find("\"layout\"")); // new keys come last
    const Settings back = Settings::load(file);
    REQUIRE(back.layout.size() == 3);
    REQUIRE(back.layout.at("palette") == s.layout.at("palette"));
    REQUIRE(back.layout.at("palette").placed);
    REQUIRE_FALSE(back.layout.at("inspector").placed);
    REQUIRE(back.layout.at("inspector").visible);
    REQUIRE_FALSE(back.layout.at("log").visible);
    REQUIRE(back.layout.at("log").collapsed);
    // a window without a full rectangle is not placed; wrong types are ignored
    std::ofstream(dir / "odd.json")
        << R"({"layout": {"a": {"x": 1, "y": 2}, "b": {"x": 1, "y": 2, "w": 0, "h": 5}, "c": 7,
                          "d": {"visible": "yes", "collapsed": true}}})";
    const Settings odd = Settings::load(dir / "odd.json");
    REQUIRE_FALSE(odd.layout.at("a").placed);
    REQUIRE_FALSE(odd.layout.at("b").placed);
    REQUIRE_FALSE(odd.layout.contains("c"));
    REQUIRE(odd.layout.at("d").visible); // the default stays for a wrong type
    REQUIRE(odd.layout.at("d").collapsed);
    fs::remove_all(dir);
}

TEST_CASE("the lock key is a new optional key, written only when it is not Ctrl+E", "[settings]")
{
    const fs::path dir = fs::temp_directory_path() / "hy-settings-test-lock";
    fs::remove_all(dir);
    const fs::path file = dir / "editor.json";
    Settings s;
    REQUIRE(s.lock_key == "Ctrl+E");
    REQUIRE(s.save(file));
    {
        std::ifstream in(file);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        REQUIRE(text.find("lock_key") == std::string::npos); // the Rust file stays as it was
    }
    s.lock_key = "F4";
    s.layout["palette"] = WindowLayout{};
    REQUIRE(s.save(file));
    REQUIRE(Settings::load(file).lock_key == "F4");
    {
        std::ifstream in(file);
        const std::string text((std::istreambuf_iterator<char>(in)), {});
        REQUIRE(text.find("\"scale\"") < text.find("\"lock_key\""));
        REQUIRE(text.find("\"lock_key\"") < text.find("\"layout\""));
    }
    {
        std::ofstream out(file);
        out << R"({"addr": "x:1", "lock_key": ""})"; // empty: the default
    }
    REQUIRE(Settings::load(file).lock_key == "Ctrl+E");
    fs::remove_all(dir);
}
