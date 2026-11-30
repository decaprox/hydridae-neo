#!/usr/bin/env bash
# CI job 5, `conformance`: golden traces against the oracle (08-testing-conformance §3.2).
#
#   conformance.sh
#
# 1. The corpus itself, always: every MANIFEST.tsv entry that is not excluded has its patch, its
#    script and its .trace file, and no .trace file is left out of the manifest. (The oracle is the
#    Rust `hyd` of the old repository; CI cannot rebuild it, so this is all that can be said about
#    the traces without an engine.)
# 2. The engine, once the tree builds `hyd` (M3): golden/check.sh compares every trace byte for
#    byte (`diff -u`). Entries a build cannot produce are skipped through HY_CONFORMANCE_SKIP
#    (SKIP of check.sh, e.g. `needs-python`); the CI image has Python, so by default none is.
#
# Environment: PRESET (default release: a different compiler mode from `dev` finds more).
set -euo pipefail

cd "$(dirname "$0")/../.."
# shellcheck source=scripts/ci/lib.sh
source scripts/ci/lib.sh

golden=docs/qt-rewrite/golden
preset="${PRESET:-release}"

echo "== corpus: $golden"
python3 -I - "$golden" <<'PY'
import csv
import sys
from pathlib import Path

golden = Path(sys.argv[1])
rows = list(csv.DictReader((golden / "MANIFEST.tsv").open(encoding="utf-8"), delimiter="\t", quoting=csv.QUOTE_NONE))
problems = []
listed = set()
used = 0
for row in rows:
    if row["notes"].startswith("excluded"):
        continue
    used += 1
    listed.add(row["id"])
    if not (golden / f"{row['id']}.trace").is_file():
        problems.append(f"{row['id']}: no {row['id']}.trace")
    if not Path(row["patch"]).is_file():
        problems.append(f"{row['id']}: no patch {row['patch']}")
    if row["script"] != "-" and not Path(row["script"]).is_file():
        problems.append(f"{row['id']}: no script {row['script']}")

for trace in sorted(golden.glob("**/*.trace")):
    entry = trace.relative_to(golden).with_suffix("").as_posix()
    if entry not in listed:
        problems.append(f"{trace}: not in MANIFEST.tsv (or excluded there)")

if problems:
    print("\n".join(problems), file=sys.stderr)
    sys.exit(1)
print(f"{used} entries, all files present")
PY

echo "== engine: preset $preset"
bash scripts/ci/configure.sh "$preset" >/dev/null
build_dir="build/$preset"
if ! hyd_defined "$build_dir"; then
  echo "no hyd target yet (it appears in M3): the engine is not compared"
  exit 0
fi

cmake --build "$build_dir" --target bin/hyd
HYD="$PWD/$build_dir/bin/hyd" SKIP="${HY_CONFORMANCE_SKIP:-}" "$golden/check.sh"
