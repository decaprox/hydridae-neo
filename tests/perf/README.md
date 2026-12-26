# Performance: the baseline of the Rust oracle

`baseline.json` holds the numbers of the Rust version (commit `485399e`) that C++ is compared with (08 §7, 01 §10).
The rule of comparison is in the file itself (`comparison`): a regression of more than 20 % is a failure; a metric with
a target in 01 §10 is held to the target too, if the oracle itself meets it.

| File | What it is |
|---|---|
| `baseline.json` | the result: the oracle (commit, compiler), machine, method, values, targets |
| `measure_oracle.py` | the driver: exports the commit, builds, measures, writes `baseline.json` |
| `oracle/` | the Rust harness `hy-bench` (benchmarks) and `hy-bench-mem` (memory per node) |
| `check_baseline.py` | the check of `baseline.json` (CTest `tools.perf_baseline`) |

The harness is **not part of the C++ build**: the driver copies `oracle/` into `crates/hy-bench/` of an export
of the reference commit, so `.workspace = true` in its `Cargo.toml` refers to the oracle's
workspace. The Rust tree is not changed: `git archive` is used, not the working directory.

## Measuring again

It needs the Rust tree beside this one (`../hydridae`, or `--rust-tree`), `cargo`, a cache of crates (the build uses
`--offline`), `taskset`, an idle machine. A full run takes about 15 minutes.

```bash
python3 -I tests/perf/measure_oracle.py            # writes tests/perf/baseline.json
python3 -I tests/perf/measure_oracle.py --only bench_cascade_chain,bench_hub_diff   # prints, leaves the file alone
```

Before measuring the driver waits until `loadavg` (1 min) falls below 1; how long it waited is in `machine.idle_wait`.
Single-core benchmarks are pinned to one CPU, jitter and the server to four CPUs on four different
physical cores (`machine.cpu_sets`): so the "4 background threads" of 08 §7 compete with the engine for cores on
any machine, not only on one with four cores. The C++ benchmarks need the same `taskset`.

## What is measured and what is not

See `status` of each entry.

- **measured**, 08 §7: `bench_cascade_chain`, `bench_fanout`, `bench_deep_graph`, `bench_metro_jitter`,
  `bench_hub_diff`, `bench_postcard`, `bench_ui_pipeline`.
- **measured**, not from 08 §7 but with a target in 01 §10: `extra_memory_per_node`, `extra_startup_hello`.
- **target-only** (a target, not a measurement): `bench_editor_paint`, `bench_video`, `extra_hyd_serve_pi4`;
  the reasons are in the field `reason`.
- The p99 of jitter with `--rt-prio` cannot be measured on Rust (it has no such flag): only the target is recorded.

## Reading the numbers

- `value` is the median of `samples`; `min`/`max` are the spread. Single maxima (`*_max_*`) are noisy: do not decide
  by them, only by medians and p95.
- Jitter is computed from the engine's histogram `lateness` (buckets 50 µs … 10 ms), so `p99_upper_us` is
  the upper bound of a bucket, not an exact value. `mean_us` and `share_over_1ms_pct` are more exact.
- `bench_ui_pipeline` includes the server's polling periods (a tick of 16 ms, widget states every 33 ms):
  they are part of the latency of the Rust version, and the C++ server is compared by the same rules.
- The number of copies `array_copies` and the ratio `heavy_over_light` check the requirement "no copies":
  the first must stay 0, the second about 1.
- `extra_memory_per_node` is the engine's heap per node `+ 1` in a chain (the graph, the node object, ports, inlet
  slots, routes), the slope between 10,000 and 20,000 nodes; the target of 01 §10 says "without the node's state",
  which cannot be separated from the rest, but `+` has little of it.
