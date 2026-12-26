# Golden traces

The expected output of `hyd trace` for the patches in `examples/` and `examples/help/`: 103 traces (6 examples, 97 help patches). The engine must give **the same text byte for byte** ([08 §3](../../docs/internals/08-testing-conformance.md)). They were first produced by the previous implementation in Rust.

- `MANIFEST.tsv` — `id`, `patch`, `until_ms`, `script`, `category`, `notes` (tab-separated, empty is `-`). `notes`: `ok`, `needs-python`, `no-runtime` or `excluded: reason`.
- `examples/<name>.trace`, `help/<name>.trace` — the output; `help/<name>.script` — the inputs.
- `passing-cpp.txt` — the entries that CTest `hyd.golden` runs. Removing an entry means accepting a regression.
- `check.sh` compares, `generate.py` generates.

## Check

```bash
ctest --preset dev -R hyd.golden
```

Or directly, from the root of the repository: `tests/golden/check.sh` (`HYD` — the path to `hyd`, `SKIP=needs-python` — without Python, `SKIP_IDS=help/video` — without `hy::cv`, `LIST=file` — only these entries). It prints `DIFF <id>` and the start of the diff.

One entry: `hyd trace PATCH --until UNTIL_MS --wall-base 0 --lib libs --lib examples/libs [--script SCRIPT]`.

## When to change them

Only when the behaviour is changed deliberately. Usually it is enough to overwrite the differing `.trace` with the command above, look through `git diff` and correct the chapter in the same commit. Editing a trace just to make the test pass is forbidden.

`generate.py` makes the whole set and `MANIFEST.tsv` again from the current examples (every patch three times; those that do not repeat are excluded). Entries of new nodes have to be added to `passing-cpp.txt`; the entry `help/chart` of the manifest points at its own copy `help/chart.hyp`, restore it by hand.

## What is not covered

- Nodes of devices, the network, MIDI, CV and the camera: their output depends on the machine. They have tests of their own with fake devices ([07 §7](../../docs/internals/07-python-plugins-devices.md)).
- The help scripts send only a `bang` or a number, so for nodes that work on arrays a trace checks loading, ports and errors but not the computation: the module's tests check that.
