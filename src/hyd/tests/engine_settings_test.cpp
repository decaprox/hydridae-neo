// The engine's settings file (X-35): defaults, a round trip, a broken file, $HYD_SETTINGS.
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "catch_amalgamated.hpp"
#include "engine_settings.hpp"

using namespace hy::hyd;
namespace fs = std::filesystem;

TEST_CASE("the engine's settings file keeps what the editor set", "[hyd][settings]")
{
    const fs::path dir = fs::temp_directory_path() / "hyd-engine-settings";
    fs::remove_all(dir);
    const fs::path file = dir / "sub" / "hyd.json";
    REQUIRE(load_engine_file(file) == EngineFile{}); // no file: the defaults
    const EngineFile f{"/home/u/venv", 1500, "pylsp -v", {"/opt/libs", "/home/u/hy-libs"}};
    REQUIRE(save_engine_file(file, f)); // the folder is made
    REQUIRE(load_engine_file(file) == f);
    std::ofstream(file) << "{ not json";
    REQUIRE(load_engine_file(file) == EngineFile{});
    std::ofstream(file) << R"({"python_venv": 3, "python_timeout_ms": -1, "lsp_command": "x"})";
    REQUIRE(load_engine_file(file) == EngineFile{"", 0, "x", {}}); // wrong types are skipped
    std::ofstream(file) << R"({"lib_dirs": ["/a", 3, "", "/b"]})";
    REQUIRE(load_engine_file(file).lib_dirs == std::vector<std::string>{"/a", "/b"});
    ::setenv("HYD_SETTINGS", file.c_str(), 1);
    REQUIRE(engine_file_path() == file);
    ::unsetenv("HYD_SETTINGS");
    REQUIRE(engine_file_path().filename() == "hyd.json");
    fs::remove_all(dir);
}
