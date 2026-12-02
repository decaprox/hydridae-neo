#!/usr/bin/env bash
# End-to-end checks of the `hyd` binary: exit codes and texts of check/fmt/libs/list-nodes on the
# examples. Usage: cli.sh HYD SOURCE_DIR [EXAMPLE_PLUGIN]
set -u
HYD="$1"
SRC="$2"
PLUGIN="${3:-}"
cd "$SRC" || exit 2
fail=0
expect() { # expect <description> <condition...>
  local what="$1"; shift
  if ! "$@"; then echo "FAIL: $what"; fail=1; fi
}
rc() { "$@" >/dev/null 2>&1; echo $?; }
contains() { case "$1" in *"$2"*) return 0 ;; *) return 1 ;; esac; }

# every example is canonical, loads without problems and `fmt --check` is silent
for f in $(find examples -name '*.hyp' | sort); do
  out="$("$HYD" fmt --check "$f" 2>&1)"; code=$?
  expect "fmt --check $f: [$out] ($code)" test -z "$out" -a "$code" = 0
done
for f in examples/hello.hyp examples/language.hyp examples/panel.hyp; do
  out="$("$HYD" check "$f" 2>/dev/null)"
  expect "check $f: [$out]" contains "$out" "$f: ok ("
done

# exit codes: 2 = cannot read, 1 = problems or not canonical
expect "check of a missing file is 2" test "$(rc "$HYD" check /nonexistent/p.hyp)" = 2
expect "unknown command is 2" test "$(rc "$HYD" frobnicate)" = 2
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/bad.hyp" <<'JSON'
{"format":"hydridae.patch","version":2,"nodes":[{"id":1,"type":"nonesuch","pos":[0,0]}],"connections":[]}
JSON
expect "check with problems is 1" test "$(rc "$HYD" check "$tmp/bad.hyp")" = 1
expect "check names the file" contains "$("$HYD" check "$tmp/bad.hyp" 2>/dev/null)" "$tmp/bad.hyp: "
cat > "$tmp/loose.hyp" <<'JSON'
{"format":"hydridae.patch","version":2,"nodes":[{"id":1,"type":"bang","pos":[0,0]}],"connections":[]}
JSON
expect "fmt --check on a loose file is 1" test "$(rc "$HYD" fmt --check "$tmp/loose.hyp")" = 1
expect "fmt rewrites" contains "$("$HYD" fmt "$tmp/loose.hyp" 2>&1)" "rewritten"
expect "fmt --check afterwards is 0" test "$(rc "$HYD" fmt --check "$tmp/loose.hyp")" = 0

# libs and list-nodes
out="$("$HYD" libs --lib examples/libs 2>/dev/null)"
expect "libs lists mathx" contains "$out" "library mathx 0.2.0"
expect "libs lists an abstraction" contains "$out" "mathx/tally"
out="$("$HYD" list-nodes --category math 2>/dev/null)"
expect "list-nodes has math" contains "$out" "[math]"
expect "list-nodes filters" test -z "$(echo "$out" | grep '^\[ui\]')"

# plugins (07 §2): --plugin, HYDRIDAE_PLUGINS, a file that is not a plugin
if [ -n "$PLUGIN" ]; then
  out="$("$HYD" libs --plugin "$PLUGIN" 2>&1)"
  expect "libs lists the plugin: [$out]" contains "$out" "plugin example 0.1.0 ($PLUGIN)"
  expect "libs lists its types" contains "$out" "  example.scale"
  out="$(HYDRIDAE_PLUGINS="$PLUGIN" "$HYD" list-nodes --category example 2>&1)"
  expect "HYDRIDAE_PLUGINS: [$out]" contains "$out" "example.metro [period-ms=100]"
  cat > "$tmp/plug.hyp" <<'JSON'
{"format":"hydridae.patch","version":2,"nodes":[{"id":1,"type":"example.scale","args":[2],"pos":[0,0]}],"connections":[]}
JSON
  expect "check with the plugin is 0" test "$(rc "$HYD" check "$tmp/plug.hyp" --plugin "$PLUGIN")" = 0
  expect "check without it is 1" test "$(rc "$HYD" check "$tmp/plug.hyp")" = 1
  out="$("$HYD" libs --plugin "$tmp/plug.hyp" 2>&1)"
  expect "a file that is not a library is a warning: [$out]" contains "$out" "warning: $tmp/plug.hyp: "
fi

exit $fail
