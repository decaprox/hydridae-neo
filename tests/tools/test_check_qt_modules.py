#!/usr/bin/env python3
"""Tests of scripts/check_qt_modules.py (card M0-02: the script must fail on a forbidden module).

Every case writes CMake files into a temporary directory and runs the script as a program, the
way CI does. Run directly: python3 -I tests/tools/test_check_qt_modules.py
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "check_qt_modules.py"
REPO_ROOT = SCRIPT.parent.parent


def run_script(*args):
    return subprocess.run([sys.executable, "-I", str(SCRIPT), *map(str, args)],
                          capture_output=True, text=True, check=False)


class CheckQtModules(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.dir = Path(self._tmp.name)

    def write(self, relative, text):
        path = self.dir / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def assertRejects(self, text, module, line=1):
        path = self.write("CMakeLists.txt", text)
        result = run_script(path)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn(f"{path}:{line}: Qt module '{module}' is not allowed", result.stdout)

    def assertAccepts(self, text):
        path = self.write("CMakeLists.txt", text)
        result = run_script(path)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    # --- the forbidden module is found whichever way it is spelled ---------------------------

    def test_imported_target(self):
        self.assertRejects("target_link_libraries(x PRIVATE Qt6::Mqtt)\n", "Mqtt")

    def test_find_package_components(self):
        self.assertRejects("find_package(Qt6 6.8 REQUIRED COMPONENTS Core Charts)\n", "Charts")

    def test_find_package_short_form(self):
        self.assertRejects("find_package(Qt6 REQUIRED Core HttpServer)\n", "HttpServer")

    def test_find_package_optional_components(self):
        self.assertRejects("find_package(Qt6 OPTIONAL_COMPONENTS Graphs)\n", "Graphs")

    def test_find_package_module_package(self):
        self.assertRejects("find_package(Qt6Mqtt REQUIRED)\n", "Mqtt")

    def test_our_functions_qt_argument(self):
        self.assertRejects("hy_add_module(server DEPS hub QT Core Network SerialBus)\n", "SerialBus")
        self.assertRejects("hy_feature(MQTT QT Core Mqtt)\n", "Mqtt")

    def test_qt_argument_stops_at_the_next_keyword(self):
        self.assertAccepts("hy_add_module(server QT Core Network DEPS hub)\n")

    def test_multiline_call_reports_the_line_of_the_call(self):
        self.assertRejects("project(x)\nhy_add_module(server\n  QT Core\n  Charts)\n", "Charts", 2)

    def test_unknown_module_is_not_assumed_safe(self):
        self.assertRejects("target_link_libraries(x PRIVATE Qt6::Sql)\n", "Sql")

    def test_private_api_is_not_the_whitelisted_module(self):
        self.assertRejects("target_link_libraries(x PRIVATE Qt6::CorePrivate)\n", "CorePrivate")

    def test_every_violation_is_reported(self):
        path = self.write("CMakeLists.txt", "Qt6::Mqtt\nQt6::Charts\n")
        result = run_script(path)
        self.assertEqual(result.returncode, 1)
        self.assertIn("'Mqtt'", result.stdout)
        self.assertIn("'Charts'", result.stdout)

    # --- the whitelist and the things that must not be reported ------------------------------

    def test_whitelisted_modules_pass(self):
        self.assertAccepts(
            "find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network WebSockets "
            "SerialPort Bluetooth Test)\n"
            "target_link_libraries(x PRIVATE Qt6::Core Qt6::Widgets)\n"
            "hy_add_module(y QT Core Bluetooth)\n")

    def test_comments_are_ignored(self):
        self.assertAccepts("# Qt6::Mqtt is GPL, we do not use it\n"
                           "#[[ find_package(Qt6 COMPONENTS Charts) ]]\n"
                           "add_library(x INTERFACE) # Qt6::Graphs\n")

    def test_variable_components_are_not_checked(self):
        self.assertAccepts("find_package(Qt6 ${HY_QT_MIN_VERSION} QUIET COMPONENTS ${F_QT})\n")

    def test_find_package_options_are_not_modules(self):
        self.assertAccepts("find_package(Qt6 6.8 QUIET GLOBAL HINTS /opt/qt COMPONENTS Core)\n")

    def test_other_packages_are_not_checked(self):
        self.assertAccepts("find_package(Python3 3.14 COMPONENTS Development.Embed)\n"
                           "hy_add_module(x EXTERNAL PkgConfig::MQTT)\n")

    # --- which files are looked at --------------------------------------------------------------

    def test_directory_scan_reads_cmakelists_and_cmake_modules(self):
        self.write("src/a/CMakeLists.txt", "hy_add_module(a QT Core)\n")
        self.write("cmake/Mod.cmake", "target_link_libraries(x PRIVATE Qt6::Charts)\n")
        result = run_script(self.dir)
        self.assertEqual(result.returncode, 1)
        self.assertIn("Mod.cmake:1:", result.stdout)

    def test_vendored_and_build_directories_are_skipped(self):
        bad = "target_link_libraries(x PRIVATE Qt6::Charts)\n"
        self.write("third_party/lib/CMakeLists.txt", bad)
        self.write("build/dev/CMakeLists.txt", bad)
        self.write("build-tsan/CMakeLists.txt", bad)
        self.write("out/CMakeCache.txt", "")
        self.write("out/CMakeLists.txt", bad)
        self.write("CMakeLists.txt", "hy_add_module(a QT Core)\n")
        result = run_script(self.dir)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_a_file_named_on_the_command_line_is_always_checked(self):
        path = self.write("third_party/lib/CMakeLists.txt", "Qt6::Charts\n")
        self.assertEqual(run_script(path).returncode, 1)

    def test_missing_path_is_a_usage_error(self):
        result = run_script(self.dir / "nope")
        self.assertEqual(result.returncode, 2)

    # --- the repository itself --------------------------------------------------------------------

    def test_the_repository_is_clean(self):
        result = run_script(REPO_ROOT)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_default_path_is_the_repository(self):
        self.assertEqual(run_script().returncode, 0)


if __name__ == "__main__":
    unittest.main()
