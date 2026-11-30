#!/usr/bin/env python3
"""Tests of cmake/HyRules.cmake: the rules of 01-architecture §3 fail the CMake configuration.

Each case configures tests/tools/module_rules/ with -DCASE=<scenario> and looks at the verdict
and the message. Needs only cmake (no compiler, no Qt). Run directly:
  HY_CMAKE_COMMAND=cmake python3 -I tests/tools/test_module_rules.py
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
FIXTURE = Path(__file__).resolve().parent / "module_rules"
CMAKE = os.environ.get("HY_CMAKE_COMMAND") or shutil.which("cmake")


@unittest.skipUnless(CMAKE, "cmake not found")
class ModuleRules(unittest.TestCase):
    def configure(self, case, testing="ON"):
        with tempfile.TemporaryDirectory() as build:
            return subprocess.run(
                [CMAKE, "-S", str(FIXTURE), "-B", build, f"-DCASE={case}",
                 f"-DBUILD_TESTING={testing}", f"-DHY_CMAKE_DIR={REPO_ROOT / 'cmake'}"],
                capture_output=True, text=True, check=False)

    def assertConfigures(self, case, **kwargs):
        result = self.configure(case, **kwargs)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def assertFails(self, case, *fragments, **kwargs):
        result = self.configure(case, **kwargs)
        self.assertNotEqual(result.returncode, 0, f"{case} was accepted:\n{result.stdout}")
        message = " ".join(result.stderr.split())  # CMake wraps long messages at 80 columns
        for fragment in fragments:
            self.assertIn(fragment, message)

    def test_allowed_tree_configures(self):
        # Includes `qtmod -> Qt6::Core`: a module listed in QT_MODULES may link Qt.
        self.assertConfigures("ok")

    def test_qt_free_module_linking_qt_directly_is_rejected(self):
        self.assertFails("qt_directly", "Module 'mid' must not link Qt", "hy_mid -> Qt6::Core")

    def test_qt_free_module_reaching_qt_through_a_module_is_rejected(self):
        self.assertFails("qt_through_a_module", "Module 'high' must not link Qt",
                         "hy_high -> hy_qtmod -> Qt6::Core")

    def test_qt_linker_flag_is_rejected(self):
        self.assertFails("qt_by_flag", "Module 'low' must not link Qt", "-lQt6Core")

    def test_dependency_on_a_module_listed_later_is_rejected(self):
        self.assertFails("upward", "Module 'low' depends on 'high'")

    def test_module_missing_from_the_table_is_rejected(self):
        self.assertFails("not_in_the_table", "Module 'stray' is not in the module list")

    def test_module_without_a_test_is_rejected(self):
        self.assertFails("no_test", "Module 'mid' has no test")

    def test_tests_are_not_demanded_when_testing_is_off(self):
        self.assertConfigures("no_test", testing="OFF")


if __name__ == "__main__":
    unittest.main()
