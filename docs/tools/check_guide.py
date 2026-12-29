#!/usr/bin/env python3
"""Checks that the user guide (docs/guide/) says what the program does.

- every relative link leads to a file, and to a heading if it has a `#part`;
- a ```text block after `<!-- trace: PATCH MS [SCRIPT] -->` is what `hyd trace` logs (a last line `…`: it
  goes on); the script (`hyd trace --script`) presses the buttons;
- every [box] in a ```hyd block is a node that exists and takes these arguments, and the wires
  between boxes of a line (`[a] → [b]`, outlet 0 to inlet 0) connect;
- every patch of examples/guide/ is mentioned, loads and runs without node errors;
- every patch of examples/nodes/ has the node it is named after, and prints what its note says;
- the pages of docs/guide/nodes/ are complete and up to date (build_nodes.py);
- the SCPI tutorial measures the pretend supply.

A patch with nodes this build does not have (Python, cameras, devices) is skipped and named. A patch
with a camera, a device or a network node is only loaded, never run: it must not touch real hardware.
Usage: check_guide.py HYD [ROOT]
"""
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_nodes  # noqa: E402

ENV = {k: v for k, v in os.environ.items() if k not in ("HYDRIDAE_LIB_PATH", "HYDRIDAE_PLUGINS")}
FENCE = re.compile(r"(?:<!-- trace: (\S+) (\d+)(?: (\S+))? -->\n)?```(\w*)\n(.*?)```", re.S)
problems: list[str] = []
skipped: list[str] = []


def hyd(*args, **kw):
    return subprocess.run([HYD, *map(str, args)], cwd=kw.pop("cwd", ROOT), env=ENV,
                          capture_output=True, text=True, timeout=60, **kw)


def trace(patch, ms, script=""):
    rows = [l.split("\t", 3) for l in hyd("trace", patch, "--until", ms, "--wall-base", 0, *LIBS,
                                          *(["--script", script] if script else [])).stdout.splitlines() if "\t" in l]
    return [r[3] for r in rows if r[1] == "log"], [r[3] for r in rows if r[1] == "error"]


def missing_types(patch):
    return re.findall(r"unknown node type `(.+?)`", (r := hyd("check", patch, *LIBS)).stdout + r.stderr)


def anchors(md: Path):
    text = re.sub(r"```.*?```", "", md.read_text(), flags=re.S)
    return {re.sub(r"[^\w\- ]", "", h.lower()).strip().replace(" ", "-")
            for h in re.findall(r"^#+ (.+)$", text, re.M)} | set(re.findall(r'<a id="(.+?)"', text))


def check_links(md: Path):
    text = re.sub(r"```.*?```", "", md.read_text(), flags=re.S)
    for link in re.findall(r"\]\(([^)\s]+)\)", text):
        if re.match(r"[a-z]+:", link):
            continue
        path, _, part = link.partition("#")
        target = (md.parent / path).resolve() if path else md
        if not target.exists():
            problems.append(f"{md.name}: no such file: {link}")
        elif part and target.suffix == ".md" and part not in anchors(target):
            problems.append(f"{md.name}: no such heading: {link}")


def check_trace(md, patch, ms, script, block):
    want = block.rstrip("\n").split("\n")
    got, _ = trace(ROOT / patch, ms, script)
    goes_on = want[-1] == "…"
    if goes_on:
        want = want[:-1]
        got = got[:len(want)]
    if got != want and not missing_types(ROOT / patch):
        problems.append(f"{md.name}: {patch} logs {got[:12]}, the text says {want}")


def boxes_patch(block):
    """The boxes and wires of a ```hyd block, one box text a line for `hyd` to parse."""
    nodes, wires = [], []
    for line in block.splitlines():
        line = line.split(" # ")[0]
        found = [(m.start(), m.end(), m[1]) for m in re.finditer(r"\[([^\[\]]+)\]", line)]
        for i, (start, _, text) in enumerate(found):
            nodes.append(text)
            if i and line[found[i - 1][1]:start].strip() == "→":
                wires.append((len(nodes) - 1, len(nodes)))
    return nodes, wires


def atom(word):
    for kind in (int, float):
        if re.match(r"[-+.\d]", word):
            try:
                return kind(word)
            except ValueError:
                pass
    return {"true": True, "false": False}.get(word, word)


def node_json(i, text):
    words = [(m[1] is not None, m[1] if m[1] is not None else m[2])
             for m in re.finditer(r'"((?:[^"\\]|\\.)*)"|(\S+)', text)]
    node, target = {"id": i, "type": words[0][1], "args": [], "attrs": {}, "pos": [0.0, 0.0]}, None
    for quoted, w in words[1:]:
        if not quoted and re.match(r"@\w", w):
            target = node["attrs"].setdefault(w[1:], [])
        else:
            (node["args"] if target is None else target).append(w if quoted else atom(w))
    node["attrs"] = {k: True if not v else v[0] if len(v) == 1 else v
                     for k, v in node["attrs"].items()}
    return node


def check_boxes(md, block):
    nodes, wires = boxes_patch(block)
    if not nodes:
        problems.append(f"{md.name}: a hyd block without [boxes]")
        return
    patch = {"format": "hydridae.patch", "version": 2,
             "nodes": [node_json(i, t) for i, t in enumerate(nodes, 1)],
             "connections": [{"from": [a, 0], "to": [b, 0], "order": 0} for a, b in wires]}
    with tempfile.TemporaryDirectory() as tmp:
        file = Path(tmp) / "boxes.hyp"
        file.write_text(json.dumps(patch))
        r = hyd("check", file, *LIBS)
        said = [l for l in (r.stdout + r.stderr).splitlines() if "boxes.hyp: " in l and ": ok (" not in l]
    known = [l for l in said if (m := re.search(r"unknown node type `(.+?)`", l)) and
             f"### `{m[1]}`" in REFERENCE]
    if said and len(known) == len(said):
        skipped.append(f"{md.name}: boxes {nodes[0]}…")
    elif said or r.returncode:
        problems.append(f"{md.name}: {nodes}: {said or r.stderr}")


def all_nodes(nodes):
    for n in nodes:
        yield n
        yield from all_nodes(n.get("patch", {}).get("nodes", []))


def check_patch(patch: Path, guide_text):
    name = patch.relative_to(ROOT)
    if patch.parent.name == "guide" and str(name) not in guide_text:
        problems.append(f"{name}: the guide does not mention it")
    r = hyd("check", patch, *LIBS)
    if missing := re.findall(r"unknown node type `(.+?)`", r.stdout + r.stderr):
        skipped.append(f"{name}: no {', '.join(missing)} in this build")
        return
    if r.returncode:
        problems.append(f"{name}: {r.stdout}{r.stderr}")
    nodes = json.loads(patch.read_text())["nodes"]
    if patch.parent.name == "nodes" and not any(build_nodes.file_of(n["type"]) == patch.stem for n in all_nodes(nodes)):
        problems.append(f"{name}: there is no `{patch.stem}` in it")
    if any(n["type"] in HARDWARE for n in all_nodes(nodes)):
        return
    log, errors = trace(patch, 1000)
    if errors:
        problems.append(f"{name}: {errors}")
    if patch.parent.name == "nodes":
        note = next(n for n in nodes if n["type"] == "note")["attrs"]["text"]
        said = re.findall(r"^- `(.*)`$", note, re.M)
        if said != log[:len(said)] or bool(log) != bool(said):
            problems.append(f"{name}: logs {log[:6]}, its note says {said}")


def check_sweep():
    patch = ROOT / "examples/guide/03-sweep.hyp"
    if missing_types(patch):
        return
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    supply = subprocess.Popen([sys.executable, "-I", ROOT / "examples/guide/sim/scpi_diode.py", str(port)],
                              stdout=subprocess.PIPE, text=True)
    try:
        supply.stdout.readline()  # it listens
        doc = json.loads(patch.read_text())
        for n in doc["nodes"]:
            if n["type"] == "scpi":
                n["args"] = [f"tcp:127.0.0.1:{port}"]
        start = next(n["id"] for n in doc["nodes"] if n["type"] == "button")
        doc["nodes"].append({"id": 999, "type": "loadbang", "pos": [0.0, 0.0]})
        doc["connections"].append({"from": [999, 0], "to": [start, 0], "order": 0})
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "sweep.hyp").write_text(json.dumps(doc))
            hyd("run", "sweep.hyp", "--duration", 7, cwd=tmp)
            rows = (Path(tmp) / "sweep.csv").read_text().split()
        if rows[0] != "volts,amps" or len(rows) != 22 or rows[-1] != "0.8,0.052576":
            problems.append(f"03-sweep.hyp: sweep.csv is {rows}")
    finally:
        supply.kill()
        supply.wait()


def main():
    guide = sorted((ROOT / "docs/guide").glob("*.md"))
    text = "\n".join(p.read_text() for p in guide)
    jobs = [(check_sweep,)]
    for md in [*guide, ROOT / "README.md"]:
        jobs.append((check_links, md))
        for patch, ms, script, kind, block in FENCE.findall(md.read_text()):
            if patch:
                jobs.append((check_trace, md, patch, ms, script, block))
            elif kind == "hyd":
                jobs.append((check_boxes, md, block))
    problems.extend(build_nodes.check())
    jobs += [(check_links, md) for md in sorted((ROOT / "docs/guide/nodes").glob("*.md"))]
    for d in ("guide", "nodes"):
        jobs += [(check_patch, p, text) for p in sorted((ROOT / "examples" / d).glob("*.hyp"))]
    with ThreadPoolExecutor(min(6, os.cpu_count() or 1)) as pool:
        for f in [pool.submit(*j) for j in jobs]:
            f.result()
    for s in sorted(skipped):
        print("SKIP:", s)
    for p in sorted(problems):
        print(p)
    print(f"guide: {len(jobs)} checks, {len(problems)} problems, {len(skipped)} skipped")
    return bool(problems)


if __name__ == "__main__":
    HYD = str(Path(sys.argv[1]).resolve())
    ROOT = Path(sys.argv[2] if len(sys.argv) > 2 else ".").resolve()
    LIBS = [a for d in ("libs", "examples/libs", "examples/guide/libs") for a in ("--lib", ROOT / d)]
    HARDWARE = {"camera"} | {n for n, d in build_nodes.read_nodes().items() if d["category"] in ("device", "midi", "net")}
    REFERENCE = (ROOT / "docs/nodes.md").read_text()
    sys.exit(main())
