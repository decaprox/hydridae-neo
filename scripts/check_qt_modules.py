#!/usr/bin/env python3
"""Fail if a CMake file uses a Qt module outside the LGPL whitelist (01-architecture §4).

Usage: check_qt_modules.py [PATH...]

PATH is a CMake file, or a directory searched for CMakeLists.txt and *.cmake files (default:
the repository root). Skipped while searching a directory: third_party/, version-control and
build directories (build/, build-*/, anything holding a CMakeCache.txt).

A Qt module is recognised in `Qt6::Name`, `Qt6Name`, `find_package(Qt6 ... COMPONENTS Name ...)`
and in the `QT Name ...` argument of our own functions (hy_add_module, hy_feature, hy_add_test).
Comments are ignored; text inside quotes is not, so a module name inside a message() string is
reported too (reword it). A component given as a ${variable} is not checked here: the call that
fills the variable is.

Exit status: 0 clean, 1 violation found, 2 usage error.

To add a Qt module: check its licence against https://doc.qt.io/qt-6/licensing.html first, then
extend ALLOWED below and the table in 01-architecture §4 together.
"""
import argparse
import re
import sys
from pathlib import Path

# 01-architecture §4: the Qt modules we may use (all LGPL).
ALLOWED = frozenset(
    {"Core", "Gui", "Widgets", "Network", "WebSockets", "SerialPort", "Bluetooth", "Test"}
)

# Modules the spec names explicitly as not usable; only used to give a better message.
KNOWN_BAD = {
    "Mqtt": "Qt MQTT is GPLv3/commercial (we use libmosquitto)",
    "Charts": "Qt Charts is GPLv3/commercial",
    "Graphs": "Qt Graphs is GPLv3/commercial",
    "DataVisualization": "Qt Data Visualization is GPLv3/commercial",
    "HttpServer": "Qt HTTP Server is a technology preview, GPLv3/commercial",
    "SerialBus": "Qt Serial Bus: licence not verified (01-architecture §4); Modbus is libmodbus",
}

SKIP_DIRS = {".git", ".hg", ".svn", "third_party", "node_modules", ".cache", "build"}

TARGET_RE = re.compile(r"(?<![A-Za-z0-9_])Qt[0-9]*::([A-Za-z0-9_]+)")
BARE_RE = re.compile(r"(?<![A-Za-z0-9_])Qt[0-9]([A-Z][A-Za-z0-9]*)(?![A-Za-z0-9])")
CALL_RE = re.compile(r"(?<![A-Za-z0-9_])([A-Za-z_][A-Za-z0-9_]*)[ \t]*\(")
KEYWORD_RE = re.compile(r"^[A-Z][A-Z0-9_]*$")
COMPONENT_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")


def blank_comments(text: str) -> str:
    """Return text with CMake comments replaced by spaces (newlines kept: offsets stay valid)."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"':
            j = i + 1
            while j < n and text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            out.append(text[i : j + 1])
            i = j + 1
        elif c == "[" and (m := re.match(r"\[(=*)\[", text[i:])):
            close = "]" + m.group(1) + "]"
            j = text.find(close, i)
            j = n if j < 0 else j + len(close)
            out.append(text[i:j])
            i = j
        elif c == "#":
            m = re.match(r"#\[(=*)\[", text[i:])
            if m:
                close = "]" + m.group(1) + "]"
                j = text.find(close, i)
                j = n if j < 0 else j + len(close)
            else:
                j = text.find("\n", i)
                j = n if j < 0 else j
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def split_args(args: str) -> list:
    """Split a command's argument text into tokens, dropping the quotes of quoted arguments."""
    return [m.group(1) if m.group(1) is not None else m.group(2)
            for m in re.finditer(r'"((?:[^"\\]|\\.)*)"|([^\s"]+)', args)]


def find_calls(text: str):
    """Yield (offset, command_name_lowercase, [arguments]) for every command call in text."""
    for m in CALL_RE.finditer(text):
        depth, j, n = 1, m.end(), len(text)
        while j < n and depth:
            ch = text[j]
            if ch == '"':
                j += 1
                while j < n and text[j] != '"':
                    j += 2 if text[j] == "\\" else 1
            elif ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            j += 1
        if depth == 0:
            yield m.start(), m.group(1).lower(), split_args(text[m.end() : j - 1])


def component_tokens(tokens) -> list:
    """Qt component names among arguments: CamelCase, so not options (REQUIRED), versions,
    paths or ${variables}."""
    return [t for t in tokens if COMPONENT_RE.match(t) and not KEYWORD_RE.match(t)]


def modules_used(text: str):
    """Yield (offset, module_name) for every use of a Qt module in blanked CMake text."""
    for m in TARGET_RE.finditer(text):
        yield m.start(), m.group(1)
    for m in BARE_RE.finditer(text):
        yield m.start(), m.group(1)
    for offset, name, args in find_calls(text):
        if name == "find_package" and args and re.fullmatch(r"Qt[56]?", args[0]):
            for comp in component_tokens(args[1:]):
                yield offset, comp
        for k, tok in enumerate(args):
            if tok == "QT":
                rest = []
                for t in args[k + 1 :]:
                    if KEYWORD_RE.match(t):
                        break
                    rest.append(t)
                for comp in component_tokens(rest):
                    yield offset, comp


def check_text(text: str):
    """Return [(line, module)] for the modules not in the whitelist, in file order."""
    blanked = blank_comments(text)
    found, seen = [], set()
    for offset, module in sorted(modules_used(blanked)):
        line = blanked.count("\n", 0, offset) + 1
        if module in ALLOWED or (line, module) in seen:
            continue
        seen.add((line, module))
        found.append((line, module))
    return found


def is_skipped_dir(path: Path) -> bool:
    name = path.name
    return (name in SKIP_DIRS or name.startswith("build-")
            or (path / "CMakeCache.txt").exists())


def cmake_files(root: Path):
    if root.is_file():
        yield root
        return
    for entry in sorted(root.iterdir()):
        if entry.is_dir():
            if not is_skipped_dir(entry):
                yield from cmake_files(entry)
        elif entry.name == "CMakeLists.txt" or entry.suffix == ".cmake":
            yield entry


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("paths", nargs="*", type=Path,
                        help="CMake files or directories (default: the repository root)")
    args = parser.parse_args(argv)

    repo_root = Path(__file__).resolve().parent.parent
    paths = args.paths or [repo_root]
    for p in paths:
        if not p.exists():
            print(f"check_qt_modules: no such file or directory: {p}", file=sys.stderr)
            return 2

    violations = 0
    checked = 0
    for root in paths:
        for path in cmake_files(root):
            checked += 1
            text = path.read_text(encoding="utf-8", errors="replace")
            for line, module in check_text(text):
                reason = KNOWN_BAD.get(module, "not in the whitelist, licence not checked")
                print(f"{path}:{line}: Qt module '{module}' is not allowed: {reason}")
                violations += 1

    if violations:
        print(f"check_qt_modules: {violations} violation(s) in {checked} file(s). Allowed: "
              f"{', '.join(sorted(ALLOWED))} (01-architecture §4). A new module needs a licence "
              "check first; then extend ALLOWED in this script and the table in the spec.",
              file=sys.stderr)
        return 1
    print(f"check_qt_modules: {checked} CMake file(s), all Qt modules are on the whitelist")
    return 0


if __name__ == "__main__":
    sys.exit(main())
