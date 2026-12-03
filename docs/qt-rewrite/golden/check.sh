#!/usr/bin/env bash
# Compares `hyd trace` of an engine with the golden traces (see README.md).
#
#   HYD=../hydridae/target/debug/hyd docs/qt-rewrite/golden/check.sh  # the Rust oracle, built in the old repository (must pass)
#   HYD=build/dev/bin/hyd SKIP=needs-python docs/qt-rewrite/golden/check.sh
#   HYD=build/dev/bin/hyd LIST=docs/qt-rewrite/golden/passing-cpp.txt docs/qt-rewrite/golden/check.sh
#   (LIST: a file with one MANIFEST id per line - only those entries run; the C++ build grows it with
#   every stage until it covers the whole corpus)
#
# Run from the repository root (the commands use the paths `libs` and `examples/...`).
# SKIP: comma-separated notes from MANIFEST.tsv (`needs-python`, `no-runtime`); entries with one of
# them are not run (a build without Python cannot produce them). SKIP_IDS: comma-separated entry ids
# not to run (a build without a module, e.g. `help/video` without hy::cv). Empty fields in
# MANIFEST.tsv are `-`. Exit code 1 if any entry differs.
set -u
HYD="${HYD:-target/debug/hyd}"
SKIP="${SKIP:-}"
SKIP_IDS="${SKIP_IDS:-}"
LIST="${LIST:-}"
DIR="$(cd "$(dirname "$0")" && pwd)"
pass=0; fail=0; skipped=0

while IFS=$'\t' read -r id patch until script category notes; do
  [ "$id" = "id" ] && continue
  if [ -n "$LIST" ] && ! grep -qxF -- "$id" "$LIST"; then continue; fi
  case "$notes" in excluded*) skipped=$((skipped + 1)); continue ;; esac
  [ "$script" = "-" ] && script=""
  skip_it=0
  IFS=',' read -ra want <<< "$SKIP"
  for s in "${want[@]}"; do
    [ -n "$s" ] && case ",$notes," in *",$s,"*) skip_it=1 ;; esac
  done
  case ",$SKIP_IDS," in *",$id,"*) skip_it=1 ;; esac
  if [ "$skip_it" = 1 ]; then skipped=$((skipped + 1)); continue; fi

  args=(trace "$patch" --until "$until" --wall-base 0 --lib libs --lib examples/libs)
  [ -n "$script" ] && args+=(--script "$script")
  if diff -u "$DIR/$id.trace" <(env -u HYDRIDAE_LIB_PATH -u HYDRIDAE_PLUGINS "$HYD" "${args[@]}" 2>/dev/null) > /tmp/golden-diff.$$; then
    pass=$((pass + 1))
  else
    fail=$((fail + 1))
    echo "DIFF $id"
    head -n 12 /tmp/golden-diff.$$
  fi
done < "$DIR/MANIFEST.tsv"

rm -f /tmp/golden-diff.$$
echo "golden traces: $pass passed, $fail differ, $skipped skipped"
[ "$fail" = 0 ]
