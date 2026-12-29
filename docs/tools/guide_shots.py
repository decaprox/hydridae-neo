#!/usr/bin/env python3
"""Makes the pictures of the user guide with the real engine and editor.

Usage: guide_shots.py [BIN_DIR] [NAME…]      (default build/release/bin, all pictures)
       guide_shots.py [BIN_DIR] nodes [TYPE…]   the pictures of the node reference (all types)

Every picture is made in a sandbox (bubblewrap, `bwrap`): no network but its own loopback, no
devices, no Bluetooth, nothing written outside a temporary folder. So a patch that opens a port or
drives a pin cannot reach real hardware, and pretend instruments may use the usual ports. The
session and settings are its own. Without a screen: the offscreen platform of Qt.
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


IMAGES = ROOT / "docs/guide/images"
NODES = ROOT / "examples/nodes"
NODE_IMAGES = ROOT / "docs/guide/nodes/images"
SIMS = ROOT / "docs/tools/pretend_devices.py"
# what somebody has pressed before the picture is taken: labels of buttons and switches
PRESSED = {"start", "heat", "record", "relay", "read", "look", "ask", "save", "play", "hello", "measure"}
PORT = 7477
# there is no such device in the sandbox: without the message that says so (the page says it)
UNPLUGGED = {"blackpill", "ble.scan", "esp32", "esp32s3", "gpio.in", "gpio.lines", "gpio.out", "mdns.advertise",
             "mdns.browse", "midi.ports", "midiin", "midiout", "ow18b", "pico2"}


def annotate(doc, patch, bins):
    """Node pictures: without the note that repeats the page; `print` shows what it has logged."""
    if patch.stem != "note":
        gone = next(n["id"] for n in doc["nodes"] if n["type"] == "note")
        doc["nodes"] = [n for n in doc["nodes"] if n["id"] != gone]
    prints = [n for n in doc["nodes"] if n["type"] == "print"]
    if not prints:
        return
    out = subprocess.run([bins / "hyd", "trace", patch, "--until", "1000", "--wall-base", "0", "--lib",
                          ROOT / "libs", "--lib", ROOT / "examples/libs"], capture_output=True, text=True)
    rows = [r.split("\t", 3) for r in out.stdout.splitlines() if "\tlog\t" in r]
    for n in prints:
        prefix = str(n.get("args", ["print"])[0]) + ": "
        said = [r[3].removeprefix(prefix) for r in rows if r[2] == f"#{n['id']}"]
        if len(said) > 6:
            said = said[:5] + ["…"]
        said = [t if len(t) <= 40 else t[:39] + "…" for t in said]
        if said:
            doc["nodes"].append({
                "id": 1000 + n["id"], "type": "note", "pos": [n["pos"][0], n["pos"][1] + 22.0],
                "attrs": {"text": "\n".join("`" + t + "`" for t in said), "tone": "weak",
                          "size": [max(80, 9 * max(map(len, said)) + 40), 18 * len(said) + 28]}})


def delay_of(doc):
    types = {n["type"] for n in doc["nodes"]}
    if "pid" in types:
        return 14000
    if types & {"chart", "histogram", "xy", "textlog"}:
        return 6000
    if any(t.startswith(("cv.", "http.", "mqtt.", "image.", "sigrok.")) or t in ("camera", "video") for t in types):
        return 4000
    return 2000


def pressed(doc):
    out = []
    for n in doc["nodes"]:
        if n["type"] in ("button", "toggle", "valve") and n.get("attrs", {}).get("label") in PRESSED:
            out.append(f"{n['id']}:{1 if n['type'] == 'valve' else 0}")
    return ",".join(out)


def wait_port(port):
    for _ in range(100):
        try:
            socket.create_connection(("127.0.0.1", port), 0.2).close()
            return
        except OSError:
            time.sleep(0.05)


def shoot(kind, name, bins, tmp):
    """Inside the sandbox: one picture, tmp/shot.png."""
    what, size, delay, select = "patch", "1400x1100", 0, ""
    if kind == "nodes":
        patch = NODES / f"{name}.hyp"
    else:
        file, what, size, delay, select = SHOTS[name]
        patch = ROOT / file
    doc = json.loads(patch.read_text())
    if kind == "nodes":
        annotate(doc, patch, bins)
        delay = delay_of(doc)
    if name == "editor":  # clear of the palette
        for n in doc["nodes"]:
            n["pos"][0] += 200.0
    press = "" if name in ("heater", "steps") else pressed(doc)
    (tmp / "patch.hyp").write_text(json.dumps(doc))
    (tmp / "readings.csv").write_text("time,volts\n" + "".join(
        f"{i / 10},{1.5 + 0.4 * (i % 20 < 10) + 0.01 * (i * 7 % 13)}\n" for i in range(60)))
    env = {k: v for k, v in os.environ.items() if not k.startswith(("HYD", "WAYLAND", "DISPLAY", "DBUS"))}
    env |= {"XDG_CONFIG_HOME": str(tmp), "XDG_STATE_HOME": str(tmp), "QT_QPA_PLATFORM": "offscreen",
            "QT_SCALE_FACTOR": "2", "LC_ALL": "C.UTF-8", "USER": "guide"}
    sims = subprocess.Popen([sys.executable, SIMS], stdout=subprocess.PIPE)
    sims.stdout.readline()  # they listen
    libs = [a for d in ("libs", "examples/libs", "examples/guide/libs") for a in ("--lib", ROOT / d)]
    engine = subprocess.Popen([bins / "hyd", *libs, "serve", "patch.hyp", "--fresh", "--root", tmp,
                               "--listen", f"127.0.0.1:{PORT}"], cwd=tmp, env=env,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        wait_port(PORT)
        cmd = [bins / "hy-editor", f"127.0.0.1:{PORT}", "--screenshot", tmp / "shot.png", "--shot", what,
               "--shot-size", size, "--shot-delay", str(delay)]
        cmd += ["--shot-select", select] if select else []
        cmd += ["--shot-press", press] if press else []
        cmd += ["--shot-plain"] if name in UNPLUGGED and kind == "nodes" else []
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=90)
        if r.returncode:
            print(r.stderr[-300:], file=sys.stderr)
        return r.returncode
    finally:
        for p in (engine, sims):
            p.terminate()
            p.wait()


def boxed(kind, name, bins):
    with tempfile.TemporaryDirectory() as tmp:
        r = subprocess.run(["bwrap", "--ro-bind", "/", "/", "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/run",
                            "--tmpfs", "/tmp", "--bind", tmp, "/tmp/shot", "--unshare-net", "--unshare-pid",
                            "--die-with-parent", sys.executable, __file__, "--inside", kind, name, bins],
                           capture_output=True, text=True, timeout=120)
        shot = Path(tmp) / "shot.png"
        if r.returncode or not shot.exists():
            return f"{name}: {r.returncode}: {r.stderr[-300:]}"
        out = (NODE_IMAGES if kind == "nodes" else IMAGES) / f"{name}.png"
        out.parent.mkdir(parents=True, exist_ok=True)
        save(shot, out)
    return None


def save(shot, out):
    """With a palette the pictures take a quarter of the space."""
    try:
        from PIL import Image
    except ImportError:
        shutil.copyfile(shot, out)
        return
    with Image.open(shot) as im:
        im.convert("RGB").quantize(256, dither=Image.Dither.NONE).save(out, optimize=True)


def main():
    args = sys.argv[1:]
    if args[:1] == ["--inside"]:
        return shoot(args[1], args[2], Path(args[3]), Path("/tmp/shot"))
    if not shutil.which("bwrap"):
        sys.exit("guide_shots.py needs bubblewrap: apt install bubblewrap")
    bins = Path(args.pop(0) if args and "/" in args[0] and args[0] != "/" else ROOT / "build/release/bin").resolve()
    kind = "guide"
    if args[:1] == ["nodes"]:
        kind, args = "nodes", args[1:]
    names = args or (sorted(p.stem for p in NODES.glob("*.hyp")) if kind == "nodes" else list(SHOTS))
    with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
        failed = [e for e in pool.map(lambda n: boxed(kind, n, bins), names) if e]
    print("\n".join(failed + [f"{len(names) - len(failed)} pictures"]))
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
