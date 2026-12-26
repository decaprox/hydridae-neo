#!/usr/bin/env python3
"""Generates the golden traces of the corpus with `hyd trace`.

    make build
    python3 -I tests/golden/generate.py

For every patch of `examples/` and `examples/help/` it runs `hyd trace` (virtual clock, fixed wall
base) three times; a patch whose three runs differ is left out and listed in MANIFEST.tsv. The
results are `<set>/<name>.trace` (the expected output), `<set>/<name>.script` (the inputs, if any)
and MANIFEST.tsv (the exact command of every entry). See README.md.
"""

import json
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
HYD = Path(os.environ.get("HYD", ROOT / "build" / "dev" / "bin" / "hyd")).resolve()
LIBS = ["libs", "examples/libs"]
RUNS = 3
UNTIL = {"examples": 3000, "help": 1000}

# Nodes that reach outside the process (devices, network, files, cameras) are only loaded:
# the script never drives them, so a trace has no side effects and does not depend on the machine.
IO_CATEGORIES = {"device", "midi", "osc", "net", "cv"}
# Patches with nodes of these categories open devices, sockets or files while they load, so what they
# print depends on the machine (ALSA ports, privileges, network): they are left out and the nodes
# are covered by their own tests with fake devices. `camera` is in the same group.
# Entries that cannot be reproduced (frames arrive from another process in real time).
EXCLUDED = {
    "examples/camera": "real-time frame source (gst-launch)",
    "help/camera": "real-time frame source (gst-launch)",
}
# Nodes that need a fixed state before they are driven.
PRELUDE = {"random": ["50 send 1 0 seed 42"]}


def hyd_trace(patch, script=None, until=1000):
    cmd = [str(HYD), "trace", patch, "--until", str(until), "--wall-base", "0"]
    for lib in LIBS:
        cmd += ["--lib", lib]
    if script:
        cmd += ["--script", script]
    env = {k: v for k, v in os.environ.items() if k not in ("HYDRIDAE_LIB_PATH", "HYDRIDAE_PLUGINS")}
    r = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True, check=False)
    return r.returncode, r.stdout, r.stderr


def categories():
    """Node type -> category, from `hyd list-nodes`."""
    out = subprocess.run([str(HYD), "list-nodes"], cwd=ROOT, capture_output=True, text=True, check=True).stdout
    cats, cat = {}, None
    for line in out.splitlines():
        if line.startswith("["):
            cat = line.strip("[]")
        elif line.startswith("  ") and not line.startswith("      ") and cat:
            cats[line.split()[0]] = cat
    return cats


def node_types(nodes):
    """Types of the nodes of a patch, subpatches included."""
    for n in nodes:
        yield n["type"]
        yield from node_types(n.get("patch", {}).get("nodes", []))


def io_types(patch, cats):
    return sorted({t for t in node_types(patch["nodes"]) if cats.get(t) in IO_CATEGORIES})


def entries(cats):
    """(id, patch, set, script lines or None, category, io node types) for every patch of the corpus."""
    for p in sorted((ROOT / "examples").glob("*.hyp")):
        patch = json.loads(p.read_text(encoding="utf-8"))
        yield f"examples/{p.stem}", p.relative_to(ROOT).as_posix(), "examples", None, "", io_types(patch, cats)
    for p in sorted((ROOT / "examples" / "help").glob("*.hyp")):
        patch = json.loads(p.read_text(encoding="utf-8"))
        nodes = {n["id"]: n for n in patch["nodes"]}
        tested = nodes[1]["type"]  # the node the help patch is about
        cat = cats.get(tested, "")
        source = nodes.get(2)
        driven = (
            source is not None
            and source["type"] in ("float", "bang")
            and source["pos"] == [40.0, 40.0]
        )
        script = None
        if driven:
            script = list(PRELUDE.get(tested, [])) + [f"{t} send 2 0 bang" for t in (100, 200, 300)]
        yield f"help/{p.stem}", p.relative_to(ROOT).as_posix(), "help", script, cat, io_types(patch, cats)


def main():
    if not HYD.exists():
        sys.exit(f"{HYD} not found: run `make build` first")
    cats = categories()
    for d in ("examples", "help"):
        (HERE / d).mkdir(exist_ok=True)
        for old in (HERE / d).iterdir():
            if old.suffix in (".trace", ".script"):
                old.unlink()

    rows, skipped = [], []
    for eid, patch, group, script, cat, io in entries(cats):
        stem = eid.split("/", 1)[1]
        until = UNTIL[group]
        if eid in EXCLUDED:
            rows.append((eid, patch, until, "-", cat or "-", f"excluded: {EXCLUDED[eid]}"))
            continue
        if io:
            rows.append((eid, patch, until, "-", cat or "-", "excluded: environment-dependent (" + " ".join(io) + ")"))
            continue
        script_rel = ""
        if script:
            script_path = HERE / group / f"{stem}.script"
            script_path.write_text(
                "# drives the node under test (#1) through its source (#2); see golden/README.md\n"
                + "\n".join(script) + "\n",
                encoding="utf-8",
            )
            script_rel = script_path.relative_to(ROOT).as_posix()
        results = [hyd_trace(patch, script_rel or None, until) for _ in range(RUNS)]
        code, out, err = results[0]
        if code != 0 or any(r != results[0] for r in results[1:]):
            if script_rel:
                (ROOT / script_rel).unlink()
            why = f"exit code {code}: {err.strip()}" if code != 0 else "the runs differ"
            rows.append((eid, patch, until, "-", cat or "-", f"excluded: {why}"))
            skipped.append(eid)
            continue
        (HERE / group / f"{stem}.trace").write_text(out, encoding="utf-8")
        notes = []
        if "engine has no async runtime" in out:
            notes.append("no-runtime")
        if cat == "python" or eid == "examples/python":
            notes.append("needs-python")
        if err.strip():
            notes.append("stderr")
        rows.append((eid, patch, until, script_rel or "-", cat or "-", ",".join(notes) or "ok"))

    with open(HERE / "MANIFEST.tsv", "w", encoding="utf-8", newline="\n") as f:
        f.write("id\tpatch\tuntil_ms\tscript\tcategory\tnotes\n")
        for r in rows:
            f.write("\t".join(str(x) for x in r) + "\n")
    done = sum(1 for r in rows if not r[5].startswith("excluded"))
    print(f"{done} traces, {len(rows) - done} excluded", file=sys.stderr)
    if skipped:
        print("not reproducible: " + ", ".join(skipped), file=sys.stderr)


if __name__ == "__main__":
    main()
