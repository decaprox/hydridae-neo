#!/usr/bin/env bash
# CI job 6, `docs-in-sync` (01-architecture §7, §9): the generated reference matches the tree.
#
#   docs_in_sync.sh
#
# Once the tree builds `hyd` (M3): `make docs` (`hyd docs --out docs/nodes.md --patches
# examples/help`) must leave the git tree unchanged, so a node without help, or a help patch that
# no longer runs, fails here. While there is no `hyd` the step is reported as skipped.
# Always: the documentation index is not stale (docs/INDEX.md, gen_index.py --check).
#
# Environment: PRESET (default release).
set -euo pipefail

cd "$(dirname "$0")/../.."
# shellcheck source=scripts/ci/lib.sh
source scripts/ci/lib.sh

preset="${PRESET:-release}"
build_dir="build/$preset"

# What `git status` and `git diff` see, so that the check also works in a tree with local edits.
tree_state() {
  git status --porcelain
  git diff HEAD | sha256sum
}

echo "== hyd docs: preset $preset"
bash scripts/ci/configure.sh "$preset" >/dev/null
if hyd_defined "$build_dir"; then
  cmake --build "$build_dir" --target bin/hyd
  # The C++ registry has every node of the reference (M10): `make docs` must leave the tree
  # unchanged. (A build without some feature has fewer nodes: hyd.docs in CTest then compares
  # only what it has, scripts/ci/docs_subset.py.)
  before="$(tree_state)"
  make docs HYD="$build_dir/bin/hyd" >/dev/null
  after="$(tree_state)"
  if [ "$before" != "$after" ]; then
    git status --short docs/nodes.md examples/help
    echo "error: make docs changed the tree: regenerate and commit docs/nodes.md, examples/help" >&2
    exit 1
  fi
  echo "docs/nodes.md and examples/help agree with the registry"
else
  echo "no hyd target yet (it appears in M3): nothing to generate"
fi

echo "== documentation index"
python3 -I docs/tools/gen_index.py --check
