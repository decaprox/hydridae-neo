#!/usr/bin/env bash
# CI job 4, `format-tidy`: clang-format and clang-tidy on the changed files (01-architecture §8, §9).
#
#   format_tidy.sh [BASE_REF]
#
# Which files: with BASE_REF, those that differ from it; on a Bitbucket pull request, those that
# differ from its destination branch; otherwise (push to main, manual run) every file.
# Only our own C++ (src/, tests/): third_party/ and firmware/ keep their upstream style, the
# same set as `make fmt-check`. Deleted files are not checked.
#
# clang-tidy needs the compile database of the `dev` preset, so that preset is configured first
# (but not built). The checks and WarningsAsErrors are those of .clang-tidy.
#
# Environment: CLANG_FORMAT, CLANG_TIDY (tool names), PRESET (default dev).
set -euo pipefail

cd "$(dirname "$0")/../.."
clang_format="${CLANG_FORMAT:-clang-format}"
clang_tidy="${CLANG_TIDY:-clang-tidy}"
preset="${PRESET:-dev}"
build_dir="build/$preset"
pattern='^(src|tests)/.*\.(cpp|hpp|h)$'

base="${1:-}"
if [ -z "$base" ] && [ -n "${BITBUCKET_PR_DESTINATION_BRANCH:-}" ]; then
  git fetch --quiet origin "$BITBUCKET_PR_DESTINATION_BRANCH"
  base=FETCH_HEAD
fi

if [ -n "$base" ]; then
  # Two dots: a pull request pipeline builds the merge of the branch into its destination, so the
  # diff against the destination tip is the change itself, and no merge base (history) is needed.
  list="$(git diff --name-only --diff-filter=ACMR "$base" HEAD)"
  echo "files changed against $base:"
else
  list="$(git ls-files)"
  echo "no base: all files"
fi

files=()
while IFS= read -r f; do
  [ -n "$f" ] && files+=("$f")
done < <(printf '%s\n' "$list" | grep -E "$pattern" || true)

if [ "${#files[@]}" -eq 0 ]; then
  echo "no C++ files to check"
  exit 0
fi
printf '  %s\n' "${files[@]}"

echo "== clang-format"
printf '%s\0' "${files[@]}" | xargs -0 "$clang_format" --dry-run -Werror

echo "== clang-tidy"
bash scripts/ci/configure.sh "$preset" >/dev/null
# A file that includes generated code (`#include "x.moc"`, ui_*.h) cannot be parsed before that
# code exists, and a fresh checkout has none: run the generators (the *_autogen targets of
# AUTOMOC/AUTOUIC/AUTORCC) without compiling anything.
targets="$(ninja -C "$build_dir" -t targets all)"
mapfile -t autogen < <(sed -n 's/^\([^: ]*_autogen\): phony$/\1/p' <<<"$targets")
if [ "${#autogen[@]}" -gt 0 ]; then
  ninja -C "$build_dir" "${autogen[@]}" >/dev/null
fi
# clang-tidy reports "N warnings generated" and "[i/n] Processing file" on stderr for every
# translation unit, mostly about code in headers that are not ours; the log is shown when it fails.
log="$(mktemp)"
trap 'rm -f "$log"' EXIT
if printf '%s\0' "${files[@]}" | xargs -0 -n 4 -P "$(nproc)" "$clang_tidy" -p "$build_dir" --quiet \
    >"$log" 2>&1; then
  echo "clang-tidy: ${#files[@]} file(s) clean"
else
  grep -Ev '^[0-9]+ warnings? generated\.$|^Suppressed [0-9]+ warnings|^Use -header-filter|^\[[0-9]+/[0-9]+\] Processing file' "$log" >&2 || true
  echo "clang-tidy failed (see above)" >&2
  exit 1
fi
