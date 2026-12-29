#!/usr/bin/env python3
"""Makes the pictures of the user guide (docs/guide/images/) with the real engine and editor.

Usage: guide_shots.py [BIN_DIR] [NAME…]      (default build/release/bin, all pictures)

Each picture has its own `hyd serve` on a free port, with a session and settings of its own, so
nothing of the user's is read or written. Without a screen: the offscreen platform of Qt.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
G = "examples/guide/"
# name: patch, what (patch, panel, window), size of the window, delay in ms, id of a selected node
SHOTS = {
    "hello": (G + "01-hello.hyp", "patch", "900x700", 700, ""),
    "signal": (G + "01-signal.hyp", "patch", "1000x800", 5500, ""),
    "signal-panel": (G + "01-signal.hyp", "panel", "1000x700", 5500, ""),
    "hot-cold": (G + "02-hot-cold.hyp", "patch", "1100x700", 700, ""),
    "order": (G + "02-order.hyp", "patch", "1000x800", 700, ""),
    "messages": (G + "02-messages.hyp", "patch", "1000x700", 700, ""),
    "feedback": (G + "02-feedback.hyp", "patch", "1000x700", 700, ""),
    "logger": (G + "03-logger.hyp", "patch", "1000x900", 9000, ""),
    "logger-panel": (G + "03-logger.hyp", "panel", "900x700", 9000, ""),
    "sweep": (G + "03-sweep.hyp", "patch", "1000x1200", 9000, ""),
    "sweep-panel": (G + "03-sweep.hyp", "panel", "900x700", 9000, ""),
    "esp32": (G + "03-esp32.hyp", "patch", "1000x800", 700, ""),
    "camera": (G + "03-camera.hyp", "patch", "1000x900", 6000, ""),
    "camera-panel": (G + "03-camera.hyp", "panel", "900x700", 6000, ""),
    "heater": (G + "03-heater.hyp", "patch", "1000x1000", 700, ""),
    "heater-panel": (G + "03-heater.hyp", "panel", "900x700", 45000, ""),
    "steps": (G + "03-steps.hyp", "patch", "1000x1000", 700, ""),
    "steps-panel": (G + "03-steps.hyp", "panel", "900x700", 11000, ""),
    "vibration": (G + "03-vibration.hyp", "patch", "1000x900", 4000, ""),
    "vibration-panel": (G + "03-vibration.hyp", "panel", "900x700", 4000, ""),
    "library": (G + "03-library.hyp", "patch", "1000x800", 700, ""),
    "python": (G + "03-python.hyp", "patch", "900x700", 5000, ""),
    "editor": (G + "01-signal.hyp", "window", "1280x760", 5500, "5"),
}


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def prepared(name, tmp):
    """The patch as the picture needs it: the sweep starts by itself against the pretend supply."""
    patch = ROOT / SHOTS[name][0]
    doc, extra = json.loads(patch.read_text()), None
    if "sweep" in name:
        port = free_port()
        extra = subprocess.Popen([sys.executable, "-I", ROOT / G / "sim/scpi_diode.py", str(port)],
                                 stdout=subprocess.PIPE)
        extra.stdout.readline()
        start = next(n["id"] for n in doc["nodes"] if n["type"] == "button")
        next(n for n in doc["nodes"] if n["type"] == "scpi")["args"] = [f"tcp:127.0.0.1:{port}"]
        doc["nodes"].append({"id": 999, "type": "loadbang", "pos": [150.0, 130.0]})
        doc["connections"].append({"from": [999, 0], "to": [start, 0], "order": 0})
    if "logger" in name:  # it records
        next(n for n in doc["nodes"] if n["type"] == "valve")["args"] = [1]
    if name in ("heater-panel", "steps-panel"):  # somebody has turned it on
        label = "heat" if "heater" in name else "start"
        node = next(n["id"] for n in doc["nodes"] if n.get("attrs", {}).get("label") == label)
        doc["nodes"].append({"id": 999, "type": "loadbang", "pos": [150.0, 130.0]})
        doc["connections"].append({"from": [999, 0], "to": [node, 0], "order": 0})
    if name == "editor":  # clear of the palette
        for n in doc["nodes"]:
            n["pos"][0] += 200.0
    out = Path(tmp) / patch.name
    out.write_text(json.dumps(doc))
    return out, extra


def shoot(name, bins):
    _, what, size, delay, select = SHOTS[name]
    with tempfile.TemporaryDirectory() as tmp:
        patch, extra = prepared(name, tmp)
        port = free_port()
        env = {k: v for k, v in os.environ.items() if not k.startswith(("HYD", "WAYLAND", "DISPLAY"))}
        env |= {"XDG_CONFIG_HOME": tmp, "XDG_STATE_HOME": tmp, "QT_QPA_PLATFORM": "offscreen",
                "QT_SCALE_FACTOR": "2", "LC_ALL": "C.UTF-8", "USER": "guide"}
        engine = subprocess.Popen([bins / "hyd", "--lib", ROOT / G / "libs", "serve", patch, "--fresh", "--root", tmp, "--listen",
                                   f"127.0.0.1:{port}"], cwd=tmp, env=env,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(100):
                try:
                    socket.create_connection(("127.0.0.1", port), 0.2).close()
                    break
                except OSError:
                    time.sleep(0.1)
            out = Path(tmp) / "shot.png"
            cmd = [bins / "hy-editor", f"127.0.0.1:{port}", "--screenshot", out, "--shot", what,
                   "--shot-size", size, "--shot-delay", str(delay)]
            if select:
                cmd += ["--shot-select", select]
            r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=90)
            if r.returncode or not out.exists():
                return f"{name}: the editor left with {r.returncode}: {r.stderr[-300:]}"
            shutil.copyfile(out, ROOT / "docs/guide/images" / f"{name}.png")
        finally:
            for p in (engine, extra):
                if p:
                    p.terminate()
                    p.wait()
    return None


def main():
    args = sys.argv[1:]
    bins = Path(args.pop(0) if args and "/" in args[0] else ROOT / "build/release/bin").resolve()
    (ROOT / "docs/guide/images").mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(4) as pool:
        failed = [e for e in pool.map(lambda n: shoot(n, bins), args or SHOTS) if e]
    print("\n".join(failed) or f"{len(args or SHOTS)} pictures")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
