// The embedded CPython and the `hydridae` SDK (07 §1.1, §1.2).
//
// The interpreter is created lazily, once, and never finalized (Python threads may outlive the
// engine; T6). Everything that touches Python objects holds the GIL (py::gil_scoped_acquire);
// between calls the GIL is released.
#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>

#include <pybind11/embed.h>

namespace hy::python {

namespace py = pybind11;

/// pybind11 types have hidden visibility; ours that hold them must too.
#define HY_PYTHON_HIDDEN __attribute__((visibility("hidden")))

/// Starts CPython and loads the SDK from the copy built into the binary. Idempotent and
/// thread-safe; the result of the first call is kept.
std::expected<void, std::string> init();

/// A virtual environment for the packages of the nodes (07 §1.1; owner, 2026-12-03): before
/// `init`. Its `site-packages` comes first on `sys.path`; a venv made without
/// `--system-site-packages` leaves the system's packages out. Refused (and not used) when it is
/// not a venv or was made with another Python than the one built in (major.minor).
std::expected<void, std::string> set_venv(const std::filesystem::path &dir);
/// What `set_venv` checks, without using it: the venv's absolute path, or why it would be refused.
std::expected<std::filesystem::path, std::string> check_venv(const std::filesystem::path &dir);
/// The version of the Python built in ("3.13.5").
std::string version();
/// Where `init` says what it found (the interpreter, the venv on `sys.path`, NumPy): a line
/// each. Before `init`; none by default.
void set_log(std::function<void(const std::string &)> log);
/// The venv in use, if any.
std::optional<std::filesystem::path> venv();
/// Its `site-packages` directory (what a language server for this engine adds to its path).
std::optional<std::filesystem::path> venv_site_packages();

/// The SDK objects C++ uses. Valid after a successful init(); use under the GIL.
struct HY_PYTHON_HIDDEN Sdk
{
    py::module_ module;
    py::object bang;
    py::object quantity;
    py::object waveform;
    py::object timeout; // hydridae.Timeout, a BaseException raised by the watchdog (07 §1.5)
    py::object array;   // hydridae.Array: a list of numbers that goes out as an array
    std::optional<py::module_> numpy; // absent when NumPy is not installed
};
const Sdk &sdk();

/// Disables NumPy for this process (tests of the "NumPy is not there" path). Before any
/// conversion; under the GIL.
void forget_numpy();

/// The SDK source built into the binary (python/hydridae/__init__.py, unchanged).
std::string_view sdk_source() noexcept;

// The engine <-> SDK contract (07 §1.2). Under the GIL; Python exceptions propagate as
// py::error_already_set.

/// `(obj, [(name, hot)…], required)` for the `py` node.
/// `name`: the node's first argument, a word (`name` in the code), or empty.
py::tuple create_inline(const std::string &code, const py::list &args, const py::dict &attrs,
                        const std::string &name = {});
/// `(obj, inlets, outlet_names, required)` for a library class.
py::tuple create_class(const py::object &cls, const py::list &args, const py::dict &attrs);
/// `(result, actions)`.
py::tuple invoke(const py::object &obj, const char *method, const py::tuple &args,
                 std::int64_t inlet, double time_s);
/// The node classes a library file declares.
py::list load_library(const std::string &path, const std::string &module_name);

/// The last line of the traceback (for the node's error) and the whole traceback (for the log).
std::pair<std::string, std::string> describe(const py::error_already_set &e);

} // namespace hy::python
