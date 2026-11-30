//! Statistics and fixtures shared by the benchmarks.

use std::time::{Duration, Instant};

use hy_core::{Graph, NodeDef, NodeId, Patch, PortRef, Value};
use hy_engine::{ClockMode, Engine, Registry};
use serde_json::{Value as Json, json};

pub fn median(samples: &[f64]) -> f64 {
    let mut s = samples.to_vec();
    s.sort_by(|a, b| a.total_cmp(b));
    let n = s.len();
    if n % 2 == 1 {
        s[n / 2]
    } else {
        (s[n / 2 - 1] + s[n / 2]) / 2.0
    }
}

/// Nearest-rank percentile, `p` in 0..=100.
pub fn percentile(samples: &[f64], p: f64) -> f64 {
    let mut s = samples.to_vec();
    s.sort_by(|a, b| a.total_cmp(b));
    let rank = ((p / 100.0) * s.len() as f64).ceil().max(1.0) as usize;
    s[rank.min(s.len()) - 1]
}

/// A metric: the median of `samples` with the spread. `better` is `"higher"` or `"lower"`.
pub fn metric(unit: &str, better: &str, samples: &[f64]) -> Json {
    let min = samples.iter().copied().fold(f64::INFINITY, f64::min);
    let max = samples.iter().copied().fold(f64::NEG_INFINITY, f64::max);
    json!({
        "value": round(median(samples)),
        "unit": unit,
        "better": better,
        "min": round(min),
        "max": round(max),
        "samples": samples.iter().map(|s| round(*s)).collect::<Vec<_>>(),
    })
}

/// A metric that is a single number (a count, a size, a check result).
pub fn scalar(unit: &str, better: &str, value: f64) -> Json {
    json!({ "value": round(value), "unit": unit, "better": better })
}

/// Four significant digits are plenty for a baseline with a 20 % threshold.
fn round(x: f64) -> f64 {
    if x == 0.0 || !x.is_finite() {
        return x;
    }
    let digits = 3 - x.abs().log10().floor() as i32;
    let k = 10f64.powi(digits);
    (x * k).round() / k
}

/// Runs `f` repeatedly until `min` has passed; returns (iterations, elapsed).
pub fn run_for(min: Duration, mut f: impl FnMut()) -> (u64, Duration) {
    let t = Instant::now();
    let mut n = 0u64;
    loop {
        for _ in 0..16 {
            f();
        }
        n += 16;
        if t.elapsed() >= min {
            return (n, t.elapsed());
        }
    }
}

/// `n` nodes `+ 1` connected in a chain, outlet 0 → inlet 0. Returns the patch, the first and
/// the last node.
pub fn chain_patch(n: usize) -> (Patch, NodeId, NodeId) {
    let mut g = Graph::new();
    let ids: Vec<NodeId> = (0..n)
        .map(|_| g.add_node(NodeDef::new("+", vec![Value::Int(1)])))
        .collect();
    for w in ids.windows(2) {
        g.connect(PortRef::new(w[0], 0), PortRef::new(w[1], 0))
            .expect("chain connection");
    }
    let mut patch = Patch::new();
    patch.graph = g;
    (patch, ids[0], ids[n - 1])
}

/// An engine with `patch` loaded; a patch that loads with problems is a bug of the harness.
pub fn load(registry: Registry, patch: Patch, clock: ClockMode) -> Engine {
    let mut e = Engine::new(registry, clock);
    let report = e.load(patch);
    assert!(report.problems.is_empty(), "load: {:?}", report.problems);
    e
}

pub fn std_registry() -> Registry {
    hy_nodes_std::registry()
}
