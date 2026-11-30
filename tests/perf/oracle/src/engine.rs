//! Engine benchmarks: cascade chain, fan-out, deep graph, metro jitter.

use std::hint::black_box;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

use hy_core::value::Array;
use hy_core::{NodeDef, NodeDoc, NodeId, Patch, PortRef, PortType, Ports, Value};
use hy_engine::metrics::JITTER_BUCKETS;
use hy_engine::{ClockMode, Ctx, Engine, Instance, Node, Registry};
use serde_json::{Value as Json, json};

use crate::common::{
    chain_patch, load, median, metric, percentile, run_for, scalar, std_registry,
};

const SAMPLES: usize = 7;

// ------------------------------------------------------------------ bench_cascade_chain

/// A chain of 1000 `+ 1`: deliveries per second on one core.
pub fn cascade_chain() -> Json {
    const LEN: usize = 1000;

    // Correctness first, on its own engine: a probe would slow the timed one down.
    {
        let (patch, head, tail) = chain_patch(LEN);
        let mut e = load(std_registry(), patch, ClockMode::Virtual);
        let probe = hy_engine::testing::probe(&mut e, tail, 0);
        e.send(PortRef::new(head, 0), Value::Float(0.0));
        assert_eq!(probe.values(), vec![Value::Float(LEN as f64)]);
    }

    let (patch, head, _) = chain_patch(LEN);
    let mut e = load(std_registry(), patch, ClockMode::Virtual);
    let to = PortRef::new(head, 0);
    let mut x = 0.0;
    let mut cascade = |e: &mut Engine| {
        x += 1.0;
        e.send(to, Value::Float(x));
    };
    run_for(Duration::from_millis(500), || cascade(&mut e)); // warm-up

    let mut rates = Vec::new();
    let mut per_delivery = Vec::new();
    for _ in 0..SAMPLES {
        let d0 = e.metrics().deliveries;
        let (_, elapsed) = run_for(Duration::from_secs(1), || cascade(&mut e));
        let deliveries = (e.metrics().deliveries - d0) as f64;
        rates.push(deliveries / elapsed.as_secs_f64());
        per_delivery.push(elapsed.as_secs_f64() * 1e9 / deliveries);
    }
    assert_eq!(e.metrics().aborted_cascades, 0);
    json!({
        "what": format!("chain of {LEN} `+ 1`, virtual clock, one thread"),
        "metrics": {
            "deliveries_per_s": metric("1/s", "higher", &rates),
            "ns_per_delivery": metric("ns", "lower", &per_delivery),
        },
    })
}

// ------------------------------------------------------------------ bench_deep_graph

/// One cascade through 10 000 `+ 1` nodes: time of the cascade.
pub fn deep_graph() -> Json {
    const LEN: usize = 10_000;
    let (patch, head, tail) = chain_patch(LEN);
    let mut e = load(std_registry(), patch, ClockMode::Virtual);
    let probe = hy_engine::testing::probe(&mut e, tail, 0);
    e.send(PortRef::new(head, 0), Value::Float(0.0));
    assert_eq!(probe.values(), vec![Value::Float(LEN as f64)]);
    // The probe stays attached; it adds one delivery and one lock per cascade, so take it out of
    // the timed part by measuring on a fresh engine.
    drop(e);

    let (patch, head, _) = chain_patch(LEN);
    let mut e = load(std_registry(), patch, ClockMode::Virtual);
    let to = PortRef::new(head, 0);
    let first = {
        let t = Instant::now();
        e.send(to, Value::Float(0.0));
        t.elapsed()
    };
    for i in 0..30 {
        e.send(to, Value::Float(f64::from(i)));
    }
    let ms: Vec<f64> = (0..400)
        .map(|i| {
            let t = Instant::now();
            e.send(to, Value::Float(f64::from(i)));
            t.elapsed().as_secs_f64() * 1e3
        })
        .collect();
    assert_eq!(e.metrics().aborted_cascades, 0);
    let p95 = percentile(&ms, 95.0);
    let max = ms.iter().copied().fold(0.0, f64::max);
    let med = median(&ms);
    json!({
        "what": format!("{LEN} `+ 1` in a chain; time of one cascade, 400 cascades after 30 warm-up"),
        "metrics": {
            "cascade_ms_median": scalar("ms", "lower", med),
            "cascade_ms_p95": scalar("ms", "lower", p95),
            "cascade_ms_max": scalar("ms", "lower", max),
            "first_cascade_ms": scalar("ms", "lower", first.as_secs_f64() * 1e3),
        },
    })
}

// ------------------------------------------------------------------ bench_fanout

/// Forwards its input to outlet 0.
struct Src;

impl Node for Src {
    fn on_input(&mut self, ctx: &mut Ctx<'_>, _inlet: usize, value: Value) {
        ctx.emit(0, value);
    }
}

/// Keeps the last value it got (so reference counts really move); optionally records where the
/// data of an array lives.
struct Sink {
    last: Option<Value>,
    seen: Option<Arc<Mutex<Vec<usize>>>>,
}

fn data_ptr(v: &Value) -> usize {
    match v {
        Value::Array(Array::F64(a)) => a.as_ptr() as usize,
        _ => 0,
    }
}

impl Node for Sink {
    fn on_input(&mut self, _ctx: &mut Ctx<'_>, _inlet: usize, value: Value) {
        if let Some(seen) = &self.seen {
            seen.lock().expect("lock").push(data_ptr(&value));
        }
        self.last = Some(value);
    }
}

fn fanout_registry(seen: Option<Arc<Mutex<Vec<usize>>>>) -> Registry {
    let mut r = Registry::new();
    r.add(NodeDoc::new("bench.src", "bench", "forwards"), |_, _| {
        let p = Ports::new()
            .hot("in", PortType::Any, "")
            .outlet("out", PortType::Any, "");
        Ok(Instance::new(Src, p))
    });
    r.add(NodeDoc::new("bench.sink", "bench", "keeps"), move |_, _| {
        let p = Ports::new().hot("in", PortType::Any, "");
        Ok(Instance::new(
            Sink {
                last: None,
                seen: seen.clone(),
            },
            p,
        ))
    });
    r
}

fn fanout_patch(targets: usize) -> (Patch, NodeId) {
    let mut patch = Patch::new();
    let src = patch.graph.add_node(NodeDef::new("bench.src", vec![]));
    for _ in 0..targets {
        let t = patch.graph.add_node(NodeDef::new("bench.sink", vec![]));
        patch
            .graph
            .connect(PortRef::new(src, 0), PortRef::new(t, 0))
            .expect("fan-out connection");
    }
    (patch, src)
}

/// One outlet to 1000 inlets; a 1 MiB array must not be copied (reference counting only).
pub fn fanout() -> Json {
    const TARGETS: usize = 1000;
    let heavy = Value::Array(Array::F64(Arc::from(vec![0.5f64; 131_072]))); // 1 MiB
    let heavy_ptr = data_ptr(&heavy);

    // Where did the array data end up? Every sink must see the original allocation.
    let seen = Arc::new(Mutex::new(Vec::new()));
    {
        let (patch, src) = fanout_patch(TARGETS);
        let mut e = load(fanout_registry(Some(seen.clone())), patch, ClockMode::Virtual);
        e.send(PortRef::new(src, 0), heavy.clone());
    }
    let seen = seen.lock().expect("lock").clone();
    assert_eq!(seen.len(), TARGETS);
    let copies = seen.iter().filter(|p| **p != heavy_ptr).count();

    let (patch, src) = fanout_patch(TARGETS);
    let mut e = load(fanout_registry(None), patch, ClockMode::Virtual);
    let to = PortRef::new(src, 0);
    let time = |e: &mut Engine, v: &Value| -> (f64, f64) {
        run_for(Duration::from_millis(300), || e.send(to, v.clone())); // warm-up
        let d0 = e.metrics().deliveries;
        let (n, elapsed) = run_for(Duration::from_secs(1), || e.send(to, v.clone()));
        let deliveries = (e.metrics().deliveries - d0) as f64;
        (
            elapsed.as_secs_f64() * 1e6 / n as f64,
            deliveries / elapsed.as_secs_f64(),
        )
    };
    let light = Value::Float(1.0);
    let (mut light_us, mut heavy_us, mut heavy_rate) = (Vec::new(), Vec::new(), Vec::new());
    for _ in 0..SAMPLES {
        light_us.push(time(&mut e, &light).0);
        let (us, rate) = time(&mut e, &heavy);
        heavy_us.push(us);
        heavy_rate.push(rate);
    }
    let ratio = median(&heavy_us) / median(&light_us);
    json!({
        "what": format!("one outlet to {TARGETS} inlets; light value = Float, heavy value = Array of 131072 f64 (1 MiB)"),
        "metrics": {
            "light_us_per_cascade": metric("us", "lower", &light_us),
            "heavy_us_per_cascade": metric("us", "lower", &heavy_us),
            "heavy_deliveries_per_s": metric("1/s", "higher", &heavy_rate),
            "heavy_over_light": scalar("ratio", "lower", ratio),
            "array_copies": scalar("count", "lower", copies as f64),
        },
    })
}

// ------------------------------------------------------------------ bench_metro_jitter

/// `metro 1` on the real clock for `secs`, with `load_threads` busy background threads.
fn jitter_run(secs: u64, load_threads: usize) -> Json {
    let mut patch = Patch::new();
    let mut metro = NodeDef::new("metro", vec![Value::Int(1)]);
    metro.attrs.insert("autostart".into(), Value::Bool(true));
    patch.graph.add_node(metro);
    let mut e = load(std_registry(), patch, ClockMode::Real);

    let stop = Arc::new(AtomicBool::new(false));
    let busy: Vec<_> = (0..load_threads)
        .map(|_| {
            let stop = stop.clone();
            thread::spawn(move || {
                let mut x = 1u64;
                while !stop.load(Ordering::Relaxed) {
                    for _ in 0..4096 {
                        x = black_box(x.wrapping_mul(6364136223846793005).wrapping_add(1));
                    }
                }
            })
        })
        .collect();
    let timer = {
        let stop = stop.clone();
        thread::spawn(move || {
            thread::sleep(Duration::from_secs(secs));
            stop.store(true, Ordering::Relaxed);
        })
    };
    e.run_realtime(&stop, |_| {});
    timer.join().expect("timer thread");
    for b in busy {
        b.join().expect("load thread");
    }

    let j = &e.metrics().lateness;
    let us = |d: Duration| d.as_secs_f64() * 1e6;
    let count = j.count as f64;
    let mut acc = 0u64;
    let mut quantile = |p: f64| -> f64 {
        acc = 0;
        for (i, n) in j.buckets.iter().enumerate() {
            acc += n;
            if acc as f64 >= p / 100.0 * count {
                return JITTER_BUCKETS.get(i).map_or(us(j.max), |b| us(*b));
            }
        }
        us(j.max)
    };
    let over_1ms: u64 = j.buckets[4..].iter().sum();
    json!({
        "events": j.count,
        "mean_us": us(j.mean()),
        "max_us": us(j.max),
        "p50_upper_us": quantile(50.0),
        "p99_upper_us": quantile(99.0),
        "share_over_1ms_pct": over_1ms as f64 / count * 100.0,
        "buckets": j.buckets,
    })
}

/// `metro 1`, 30 s idle and 30 s with 4 busy threads; `runs` repetitions of each.
pub fn metro_jitter(secs: u64, runs: usize) -> Json {
    let labels: Vec<String> = JITTER_BUCKETS
        .iter()
        .map(|b| format!("<= {} us", b.as_micros()))
        .chain(["> 10000 us".to_owned()])
        .collect();
    let mut out = serde_json::Map::new();
    let mut metrics = serde_json::Map::new();
    for (name, threads) in [("idle", 0usize), ("load4", 4usize)] {
        let results: Vec<Json> = (0..runs).map(|_| jitter_run(secs, threads)).collect();
        let col = |key: &str| -> Vec<f64> {
            results
                .iter()
                .map(|r| r[key].as_f64().expect("number"))
                .collect()
        };
        for (key, unit) in [
            ("mean_us", "us"),
            ("p99_upper_us", "us"),
            ("max_us", "us"),
            ("share_over_1ms_pct", "%"),
        ] {
            metrics.insert(format!("{name}_{key}"), metric(unit, "lower", &col(key)));
        }
        out.insert(name.to_owned(), Json::Array(results));
    }
    json!({
        "what": format!("`metro 1`, real clock, {secs} s per run, {runs} runs; idle and with 4 busy threads"),
        "bucket_labels": labels,
        "metrics": metrics,
        "runs": out,
    })
}
