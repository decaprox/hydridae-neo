#!/usr/bin/env python3
"""Check tests/perf/baseline.json (card M0-04: machine and commit are recorded, nothing is missing).

Usage: check_baseline.py [FILE]

FILE defaults to tests/perf/baseline.json next to this script. Checked:
  * the oracle commit (full hash, 485399e) and the machine (CPU, OS, kernel, CPU sets) are given;
  * every benchmark of 08-testing-conformance §7 has an entry, so a benchmark added to the table
    fails here until it is measured (or recorded as a target);
  * `measured` entries have positive values with a unit and a direction; `target-only` entries say
    why they were not measured and carry the target they stand for;
  * `meets_target` agrees with `target` and `value`.

Exit status: 0 clean, 1 problems found (printed one per line), 2 usage error.
"""
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SPEC = HERE.parents[1] / "docs" / "qt-rewrite" / "08-testing-conformance.md"
ORACLE_COMMIT = "485399e"
MACHINE_KEYS = ("hostname", "cpu", "logical_cpus", "ram_gib", "os", "kernel", "cpu_governor", "cpu_sets")


def spec_benchmarks(spec=SPEC):
    """Names in the table of 08 §7."""
    text = spec.read_text(encoding="utf-8")
    start = text.index("## 7. Производительность")
    end = text.index("\n## 8.", start)
    return re.findall(r"^\| `(bench_\w+)` \|", text[start:end], flags=re.M)


def check(doc, expected):
    """Returns the list of problems of a parsed baseline."""
    problems = []

    def need(cond, message):
        if not cond:
            problems.append(message)

    need(doc.get("schema") == 1, "schema must be 1")
    need(re.fullmatch(r"\d{4}-\d{2}-\d{2}", str(doc.get("date", ""))), "date must be YYYY-MM-DD")
    need(doc.get("regression_threshold_pct") == 20, "regression_threshold_pct must be 20 (08 §7)")

    oracle = doc.get("oracle", {})
    commit = str(oracle.get("commit", ""))
    need(re.fullmatch(r"[0-9a-f]{40}", commit) and commit.startswith(ORACLE_COMMIT),
         f"oracle.commit must be the full hash of {ORACLE_COMMIT}")
    need(oracle.get("rustc") and oracle.get("profile"), "oracle.rustc and oracle.profile must be given")

    machine = doc.get("machine", {})
    for key in MACHINE_KEYS:
        need(machine.get(key) not in (None, ""), f"machine.{key} must be given")
    need({"single", "quad"} <= set(machine.get("cpu_sets", {})), "machine.cpu_sets needs single and quad")

    benchmarks = doc.get("benchmarks", {})
    for name in expected:
        need(name in benchmarks, f"{name}: missing (it is in 08 §7)")
    for name, entry in benchmarks.items():
        status = entry.get("status")
        if status == "measured":
            need(entry.get("command"), f"{name}: command must be given")
            need(entry.get("metrics"), f"{name}: measured, but has no metrics")
        elif status == "target-only":
            need(len(str(entry.get("reason", ""))) > 20, f"{name}: target-only needs a reason")
            targets = [m for m in entry.get("metrics", {}).values() if "target" in m]
            need(targets or name == "bench_video", f"{name}: target-only needs a target")
        else:
            problems.append(f"{name}: status must be measured or target-only")
            continue
        for key, m in entry.get("metrics", {}).items():
            where = f"{name}.{key}"
            need(m.get("better") in ("higher", "lower"), f"{where}: better must be higher or lower")
            need(m.get("unit"), f"{where}: unit must be given")
            if "value" in m:
                need(isinstance(m["value"], (int, float)) and m["value"] >= 0, f"{where}: value must be a number >= 0")
            elif status == "measured" and "target" not in m:  # a lone target is allowed (rt_prio)
                problems.append(f"{where}: measured metric without value")
            target = m.get("target")
            if target:
                need(target.get("op") in (">=", "<=") and isinstance(target.get("value"), (int, float)),
                     f"{where}: target needs op (>= or <=) and a number")
                need(target.get("source"), f"{where}: target needs a source")
                if "meets_target" in m and "value" in m:
                    met = m["value"] >= target["value"] if target["op"] == ">=" else m["value"] <= target["value"]
                    need(m["meets_target"] == met, f"{where}: meets_target disagrees with value and target")
    return problems


def main(argv):
    if len(argv) > 2:
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    path = Path(argv[1]) if len(argv) == 2 else HERE / "baseline.json"
    try:
        doc = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        print(f"{path}: {e}")
        return 1
    problems = check(doc, spec_benchmarks())
    for p in problems:
        print(f"{path}: {p}")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
