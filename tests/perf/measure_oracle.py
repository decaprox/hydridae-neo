#!/usr/bin/env python3
"""Measure the Rust oracle and write tests/perf/baseline.json (card M0-04, 08-testing-conformance §7).

Usage: measure_oracle.py [--rust-tree DIR] [--commit REV] [--work DIR] [--out FILE]
                         [--jitter-secs N] [--jitter-runs N] [--samples N] [--only NAME,...]

What it does:
  1. exports REV (default 485399e) of the Rust repository with `git archive` into WORK/src: the
     measured tree is exactly that commit, whatever is checked out or modified in --rust-tree;
  2. copies tests/perf/oracle/ (the harness) to crates/hy-bench/ of the export and builds it and
     `hyd` in release mode (cargo build --release --offline);
  3. runs the benchmarks, pinned with `taskset` (one CPU for single-thread benchmarks, four CPUs
     on four different cores for jitter and the server benchmark);
  4. writes FILE: machine, commit, date, method, values, and the targets of 01-architecture §10.

Run it on an otherwise idle machine; a full run takes about 10 minutes (jitter alone: 6 x 30 s).
--only runs a subset of the benchmarks and prints the result instead of writing FILE.
"""
import argparse
import datetime
import json
import os
import platform
import shutil
import socket
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
HARNESS = REPO / "tests" / "perf" / "oracle"
DEFAULT_RUST_TREE = REPO.parent / "hydridae"
DEFAULT_COMMIT = "485399e"
THRESHOLD_PCT = 20

# Benchmarks of 08 §7 in the order of the table: (name, harness command, CPU set, what it needs).
BENCHES = [
    ("bench_cascade_chain", ["cascade-chain"], "single"),
    ("bench_fanout", ["fanout"], "single"),
    ("bench_deep_graph", ["deep-graph"], "single"),
    ("bench_metro_jitter", ["metro-jitter"], "quad"),
    ("bench_hub_diff", ["hub-diff"], "single"),
    ("bench_postcard", ["postcard"], "single"),
    ("bench_ui_pipeline", ["ui-pipeline"], "quad"),
]
# Measured too, because 01 §10 gives a target for them and the oracle can be measured at once.
EXTRAS = [
    ("extra_memory_per_node", "single"),
    ("extra_startup_hello", "quad"),
]

# Targets of 01 §10: (benchmark, metric) -> (operator, value, row of the table).
TARGETS = {
    ("bench_cascade_chain", "deliveries_per_s"): (">=", 5e6, "throughput of a cascade, one core"),
    ("bench_deep_graph", "cascade_ms_median"): ("<=", 10, "cascade of 10 000 nodes"),
    ("bench_metro_jitter", "idle_p99_upper_us"): ("<=", 1000, "`metro 1` jitter p99, no load"),
    ("bench_metro_jitter", "idle_max_us"): ("<=", 5000, "`metro 1` jitter max, no load"),
    ("bench_ui_pipeline", "latency_ms_p95"): ("<=", 50, "slider to indicator, p95"),
    ("extra_memory_per_node", "bytes_per_node"): ("<=", 512, "memory per node"),
    ("extra_startup_hello", "startup_ms"): ("<=", 100, "start of `hyd run examples/hello.hyp` (first output line)"),
}

# Not measurable on the Rust tree: only the target is recorded (card M0-04: "цель, не измерение").
TARGET_ONLY = {
    "bench_editor_paint": {
        "spec": "08 §7",
        "what": "PatchView::paintEvent on 500 nodes / 800 connections, ms per frame",
        "reason": (
            "The Rust editor is iced (ADR-0008): there is no PatchView and no paintEvent, its "
            "canvas needs a window and a GPU or the software renderer, and a number taken there "
            "would not be comparable with a Qt paint. The target comes from 01 §10."
        ),
        "metrics": {
            "fps_laptop": {"unit": "1/s", "better": "higher",
                           "target": {"op": ">=", "value": 60, "source": "01 §10: pan and zoom, 500 nodes, laptop"}},
            "fps_raspberry_pi_5": {"unit": "1/s", "better": "higher",
                                   "target": {"op": ">=", "value": 20, "source": "01 §10: pan and zoom, 500 nodes, Raspberry Pi 5"}},
        },
    },
    "bench_video": {
        "spec": "08 §7",
        "what": "`video`: frames per second and CPU at 640x480@15",
        "reason": (
            "The `video` widget is drawn by the client; the Rust client is iced and cannot be "
            "measured without a display. The engine side (camera -> video node) would measure "
            "only half of what the C++ benchmark measures. The specification gives no number for "
            "it (not in 01 §10, not in 07 §6.3): fix one in M10-03 when the widget exists."
        ),
        "metrics": {},
    },
    "extra_hyd_serve_pi4": {
        "spec": "01 §10",
        "what": "`hyd serve` on a Raspberry Pi 4, a simple patch, one client: CPU and RSS",
        "reason": "Needs a Raspberry Pi 4; the machine of the baseline is a laptop.",
        "metrics": {
            "cpu_pct_of_one_core": {"unit": "%", "better": "lower",
                                    "target": {"op": "<=", "value": 15, "source": "01 §10"}},
            "rss_mb": {"unit": "MB", "better": "lower",
                       "target": {"op": "<=", "value": 80, "source": "01 §10"}},
        },
    },
}

TARGET_ONLY_JITTER = {
    "rt_prio_p99_upper_us": {
        "unit": "us", "better": "lower",
        "target": {"op": "<=", "value": 200, "source": "01 §10: with --rt-prio"},
        "note": "the Rust engine has no --rt-prio: target only",
    },
}


def run(cmd, **kwargs):
    kwargs.setdefault("check", True)
    return subprocess.run([str(c) for c in cmd], text=True, **kwargs)


def out(cmd, **kwargs):
    return run(cmd, capture_output=True, **kwargs).stdout.strip()


# ------------------------------------------------------------------------------------ machine

def cpu_sets():
    """One CPU (`single`) and four CPUs on four cores (`quad`), first hardware thread of each
    core, skipping core 0 (it takes most interrupts)."""
    first = {}
    for line in out(["lscpu", "-p=CPU,CORE"]).splitlines():
        if line.startswith("#"):
            continue
        cpu, core = (int(x) for x in line.split(","))
        first.setdefault(core, cpu)
    cores = sorted(first)
    pool = cores[1:] if len(cores) > 5 else cores
    if len(pool) < 5:
        sys.exit("measure_oracle.py: need at least 5 physical cores for the CPU sets")
    quad = [first[c] for c in pool[:4]]
    return {"single": [first[pool[4]]], "quad": quad}


def read(path):
    try:
        return Path(path).read_text().strip()
    except OSError:
        return None


def wait_idle(limit=1.0, timeout=900):
    """Wait until the 1-minute load average drops below `limit` (the build just ran). Returns a
    note for the file: how long it waited, or that it gave up."""
    start = time.monotonic()
    while os.getloadavg()[0] > limit:
        if time.monotonic() - start > timeout:
            return f"load average still {os.getloadavg()[0]:.2f} after {timeout} s: measured on a busy machine"
        time.sleep(10)
    return f"waited {time.monotonic() - start:.0f} s for the load average to drop below {limit}"


def machine_info(sets):
    lscpu = {}
    for line in out(["lscpu"]).splitlines():
        key, _, value = line.partition(":")
        lscpu[key.strip()] = value.strip()
    os_name = ""
    for line in (read("/etc/os-release") or "").splitlines():
        if line.startswith("PRETTY_NAME="):
            os_name = line.split("=", 1)[1].strip('"')
    mem_kb = next(int(l.split()[1]) for l in read("/proc/meminfo").splitlines() if l.startswith("MemTotal"))
    return {
        "hostname": socket.gethostname(),
        "cpu": lscpu.get("Model name"),
        "logical_cpus": int(lscpu["CPU(s)"]),
        "threads_per_core": int(lscpu["Thread(s) per core"]),
        "cores_per_socket": int(lscpu["Core(s) per socket"]),
        "cpu_max_mhz": round(float(lscpu.get("CPU max MHz", 0))),
        "ram_gib": round(mem_kb / 1048576, 1),
        "os": os_name,
        "kernel": platform.release(),
        "arch": platform.machine(),
        "cpu_governor": read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"),
        "cpu_boost": read("/sys/devices/system/cpu/cpufreq/boost"),
        "cpu_sets": {name: ",".join(map(str, cpus)) for name, cpus in sets.items()},
        "loadavg_at_start": [round(x, 2) for x in os.getloadavg()],
    }


# ------------------------------------------------------------------------------------ oracle

def export_and_build(args, work):
    tree = args.rust_tree
    full = out(["git", "-C", tree, "rev-parse", "--verify", f"{args.commit}^{{commit}}"])
    subject = out(["git", "-C", tree, "log", "-1", "--format=%s", full])
    src = work / "src"
    if src.exists():
        shutil.rmtree(src)
    src.mkdir(parents=True)
    archive = subprocess.Popen(["git", "-C", str(tree), "archive", "--format=tar", full], stdout=subprocess.PIPE)
    run(["tar", "-x", "-C", src], stdin=archive.stdout)
    if archive.wait() != 0:
        sys.exit("measure_oracle.py: git archive failed")
    shutil.copytree(HARNESS, src / "crates" / "hy-bench")
    env = dict(os.environ, CARGO_TARGET_DIR=str(work / "target"))
    cargo = ["cargo", "build", "--release", "-p", "hy-bench", "-p", "hyd"]
    if not args.online:
        cargo.append("--offline")
    print("building the oracle (release)...", file=sys.stderr)
    run(cargo, cwd=src, env=env)
    return {
        "commit": full,
        "subject": subject,
        "tree": "git archive of the commit: no local changes",
        "rustc": out(["rustc", "--version"], cwd=src),
        "cargo": out(["cargo", "--version"], cwd=src),
        "profile": "release (cargo defaults: opt-level 3, no LTO, 16 codegen units)",
        "hyd_features": "default (python, plugins, ble, sigrok, midi, osc, serial, mqtt, net, scpi, modbus, gpio, cv)",
    }, src, work / "target" / "release"


def taskset(sets, which):
    return ["taskset", "-c", ",".join(map(str, sets[which]))]


def harness(bins, sets, cpu, argv, shown=None):
    """Runs `hy-bench ARGV` pinned to a CPU set; `shown` is the command line recorded in the file."""
    cmd = taskset(sets, cpu) + [bins / "hy-bench", *argv]
    print("+ " + " ".join(map(str, cmd)), file=sys.stderr)
    result = json.loads(run(cmd, capture_output=True).stdout)
    result["command"] = "hy-bench " + " ".join(shown or argv)
    return result


def startup_hello(bins, src, sets, runs=40):
    """Time from the start of `hyd run hello.hyp` to its first line of output (the patch prints at
    load), in a directory without libs/ so that no Python library is loaded."""
    with tempfile.TemporaryDirectory() as tmp:
        shutil.copy(src / "examples" / "hello.hyp", tmp)
        cmd = [str(c) for c in taskset(sets, "quad") + [bins / "hyd", "run", "hello.hyp"]]
        times = []
        for i in range(runs + 5):
            t = time.perf_counter()
            proc = subprocess.Popen(cmd, cwd=tmp, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            first = proc.stdout.readline()
            elapsed = (time.perf_counter() - t) * 1e3
            proc.kill()
            proc.wait()
            if not first:
                sys.exit("measure_oracle.py: hyd run printed nothing")
            if i >= 5:
                times.append(elapsed)
    return {
        "what": "time from the start of `hyd run hello.hyp` to its first line of output, "
                f"{runs} runs after 5 warm-up, working directory without libs/ (no Python library is loaded)",
        "command": "hyd run hello.hyp",
        "metrics": {
            "startup_ms": metric("ms", "lower", times),
        },
    }


def metric(unit, better, samples):
    return {
        "value": round(statistics.median(samples), 3),
        "unit": unit,
        "better": better,
        "min": round(min(samples), 3),
        "max": round(max(samples), 3),
        "samples": [round(s, 3) for s in samples],
    }


# Metrics where the owner decided that the target binds even though the oracle misses it
# (2026-11-30): the C++ port must meet it, not just match the oracle.
HOLD_TARGET = {("extra_memory_per_node", "bytes_per_node")}


def judge(name, result):
    """Attach the 01 §10 target to the metrics that have one and say whether the oracle meets it."""
    for key, m in result["metrics"].items():
        if (name, key) in TARGETS:
            op, value, row = TARGETS[(name, key)]
            m["target"] = {"op": op, "value": value, "source": f"01 §10: {row}"}
            m["meets_target"] = m["value"] >= value if op == ">=" else m["value"] <= value
            if (name, key) in HOLD_TARGET:
                m["bound"] = "target"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--rust-tree", type=Path, default=DEFAULT_RUST_TREE, help="the Rust repository")
    ap.add_argument("--commit", default=DEFAULT_COMMIT, help="the oracle commit")
    ap.add_argument("--work", type=Path, help="export and build directory (default: a new temporary one)")
    ap.add_argument("--out", type=Path, default=REPO / "tests" / "perf" / "baseline.json")
    ap.add_argument("--jitter-secs", type=int, default=30)
    ap.add_argument("--jitter-runs", type=int, default=3)
    ap.add_argument("--samples", type=int, default=800, help="samples of bench_ui_pipeline")
    ap.add_argument("--only", help="comma-separated benchmark names; prints instead of writing --out")
    ap.add_argument("--online", action="store_true", help="let cargo use the network")
    args = ap.parse_args()

    work = args.work or Path(tempfile.mkdtemp(prefix="hy-oracle-"))
    work.mkdir(parents=True, exist_ok=True)
    oracle, src, bins = export_and_build(args, work)
    sets = cpu_sets()
    idle_note = wait_idle()
    machine = machine_info(sets)
    machine["idle_wait"] = idle_note
    only = set(args.only.split(",")) if args.only else None
    want = lambda name: only is None or name in only  # noqa: E731

    benchmarks = {}
    for name, argv, cpu in BENCHES:
        if not want(name):
            continue
        extra, shown = [], None
        if name == "bench_metro_jitter":
            extra = ["--secs", str(args.jitter_secs), "--runs", str(args.jitter_runs)]
        if name == "bench_ui_pipeline":
            serve_dir = work / "serve"
            serve_dir.mkdir(exist_ok=True)
            extra = ["--hyd", str(bins / "hyd"), "--dir", str(serve_dir), "--samples", str(args.samples)]
            shown = [*argv, "--hyd", "<hyd>", "--dir", "<dir>", "--samples", str(args.samples)]
        result = harness(bins, sets, cpu, argv + extra, shown and shown)
        result = {"status": "measured", "spec": "08 §7", **result}
        if name == "bench_metro_jitter":
            result["metrics"].update({k: dict(v) for k, v in TARGET_ONLY_JITTER.items()})
        judge(name, result)
        benchmarks[name] = result
    if want("extra_memory_per_node"):
        cmd = taskset(sets, "single") + [bins / "hy-bench-mem"]
        print("+ " + " ".join(map(str, cmd)), file=sys.stderr)
        r = json.loads(run(cmd, capture_output=True).stdout)
        r.update(command="hy-bench-mem", status="measured", spec="01 §10 (not in 08 §7)")
        judge("extra_memory_per_node", r)
        benchmarks["extra_memory_per_node"] = r
    if want("extra_startup_hello"):
        r = {"status": "measured", "spec": "01 §10 (not in 08 §7)", **startup_hello(bins, src, sets)}
        judge("extra_startup_hello", r)
        benchmarks["extra_startup_hello"] = r
    for name, entry in TARGET_ONLY.items():
        if want(name):
            benchmarks[name] = {"status": "target-only", **entry}

    baseline = {
        "schema": 1,
        "purpose": "Performance of the Rust oracle; the C++ port must not be worse (08 §7).",
        "date": datetime.date.today().isoformat(),
        "oracle": oracle,
        "machine": machine,
        "regression_threshold_pct": THRESHOLD_PCT,
        "comparison": (
            f"A candidate fails when a metric with better=higher falls below value*(1-{THRESHOLD_PCT}/100), "
            f"or a metric with better=lower rises above value*(1+{THRESHOLD_PCT}/100). Metrics with a "
            "`target` are also held to it unless the oracle itself misses it (meets_target=false): "
            "then the oracle value is the bound, except metrics marked bound=target (the owner decided the "
            "target binds). Entries with status target-only have no oracle "
            "value; the target is the bound."
        ),
        "benchmarks": benchmarks,
    }
    text = json.dumps(baseline, indent=2, ensure_ascii=False) + "\n"
    if only:
        print(text)
    else:
        args.out.write_text(text)
        print(f"wrote {args.out}", file=sys.stderr)


if __name__ == "__main__":
    main()
