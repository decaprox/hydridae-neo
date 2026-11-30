# Shared by the scripts in this directory (source it, do not run it).

# hyd_defined BUILD_DIR: true when the configured tree builds the `hyd` executable
# (build/<preset>/bin/hyd; it appears with the CLI in M3). The jobs `conformance` and
# `docs-in-sync` check `hyd` itself once it exists; while it does not they check what they can
# without it. Detecting the target, not the file, means a `hyd` that stops building fails the job
# instead of being skipped.
hyd_defined() {
  # Not `ninja ... | grep -q`: grep exits at the first match, ninja gets SIGPIPE and pipefail
  # reports the pipeline as failed.
  local targets
  targets="$(ninja -C "$1" -t targets all)"
  grep -q '^bin/hyd:' <<<"$targets"
}
