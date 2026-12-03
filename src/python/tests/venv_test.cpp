// A venv for the packages of the Python nodes (owner, 2026-12-03): its own binary, the interpreter
// is one per process and is set up before it starts.
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "catch_amalgamated.hpp"
#include "hy/python/runtime.hpp"
#include "hy_test_skip.hpp"

using namespace hy;
namespace fs = std::filesystem;

TEST_CASE("a venv: its packages come first, the system's are left out, others are refused",
          "[python]")
{
    HY_REQUIRE_PROGRAM(python, "python3");
    const fs::path dir = fs::temp_directory_path() / "hy-venv-test";
    fs::remove_all(dir);
    REQUIRE(std::system(("python3 -m venv --without-pip " + dir.string()).c_str()) == 0);
    const auto sp = [&] {
        for (const auto &e : fs::directory_iterator(dir / "lib"))
            return e.path() / "site-packages";
        return fs::path();
    }();
    std::ofstream(sp / "hy_venv_probe.py") << "VALUE = 42\n";

    // not a venv; a venv of another Python
    REQUIRE_FALSE(python::set_venv(fs::temp_directory_path()));
    const fs::path other = fs::temp_directory_path() / "hy-venv-other";
    fs::create_directories(other / "lib");
    std::ofstream(other / "pyvenv.cfg") << "home = /usr/bin\nversion = 3.9.1\n";
    const auto refused = python::set_venv(other);
    REQUIRE_FALSE(refused);
    REQUIRE(refused.error().find("3.9.1") != std::string::npos);
    REQUIRE_FALSE(python::venv());

    REQUIRE(python::set_venv(dir));
    REQUIRE(python::venv_site_packages() == fs::weakly_canonical(sp));
    REQUIRE(python::init());
    {
        pybind11::gil_scoped_acquire gil;
        const auto probe = pybind11::module_::import("hy_venv_probe");
        REQUIRE(probe.attr("VALUE").cast<int>() == 42);
        const auto util = pybind11::module_::import("importlib.util");
        // made without --system-site-packages: the system's NumPy is not there
        REQUIRE(util.attr("find_spec")("numpy").is_none());
        REQUIRE(pybind11::module_::import("sys").attr("prefix").cast<std::string>() ==
                fs::weakly_canonical(dir).string());
    }
    fs::remove_all(dir);
    fs::remove_all(other);
}
