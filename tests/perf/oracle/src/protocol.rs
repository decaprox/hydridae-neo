//! Protocol benchmarks: `Snapshot::diff` and the postcard codec.

use std::hint::black_box;
use std::path::PathBuf;
use std::sync::Arc;
use std::time::{Duration, Instant};

use hy_core::value::{Array, Waveform};
use hy_core::{NodeId, Symbol, Timestamp, Value};
use hy_engine::ClockMode;
use hy_protocol::{ServerMsg, Snapshot, decode, encode};
use hy_server::{Hub, HubConfig};
use serde_json::{Value as Json, json};

use crate::common::{chain_patch, load, metric, scalar, std_registry};

const SAMPLES: usize = 9;
const NODES: usize = 5000;

/// The snapshot a client gets for a chain of `n` `+ 1` nodes (built by the real hub).
fn snapshot(n: usize) -> Snapshot {
    let (patch, _, _) = chain_patch(n);
    let e = load(std_registry(), patch, ClockMode::Virtual);
    let hub = Hub::new(
        HubConfig {
            root: PathBuf::from("."),
            engine_version: "bench".to_owned(),
            viewers_control: false,
        },
        &e,
    );
    hub.snapshot(&e)
}

/// Time of `f` in nanoseconds per call, `SAMPLES` samples of about 200 ms each.
fn time_ns(mut f: impl FnMut()) -> Vec<f64> {
    for _ in 0..3 {
        f();
    }
    // Calibrate the batch size to about 200 ms.
    let t = Instant::now();
    f();
    let one = t.elapsed().max(Duration::from_nanos(1));
    let batch = (Duration::from_millis(200).as_nanos() / one.as_nanos()).max(1) as u64;
    (0..SAMPLES)
        .map(|_| {
            let t = Instant::now();
            for _ in 0..batch {
                f();
            }
            t.elapsed().as_secs_f64() * 1e9 / batch as f64
        })
        .collect()
}

fn us(ns: Vec<f64>) -> Vec<f64> {
    ns.into_iter().map(|x| x / 1e3).collect()
}

/// `Snapshot::diff` on 5000 nodes with one changed.
pub fn hub_diff() -> Json {
    let old = snapshot(NODES);
    assert_eq!(old.nodes.len(), NODES);
    let mut new = old.clone();
    new.revision += 1;
    new.nodes[NODES / 2].pos = [123.0, 456.0];
    let d = old.diff(&new).expect("one change");
    assert_eq!((d.upserted.len(), d.removed.len()), (1, 0));
    assert!(d.connections.is_none());
    assert!(old.diff(&old.clone()).is_none());

    let t = time_ns(|| {
        black_box(black_box(&old).diff(black_box(&new)));
    });
    json!({
        "what": format!("Snapshot::diff, {NODES} nodes ({} connections), one node moved", old.connections.len()),
        "metrics": { "diff_us": metric("us", "lower", &us(t)) },
    })
}

/// Encoding and decoding of a 5000-node snapshot and of `UiStates` with a 100 000-point waveform.
pub fn postcard() -> Json {
    let snap = ServerMsg::Snapshot(snapshot(NODES));
    let snap_bytes = encode(&snap);
    assert_eq!(decode::<ServerMsg>(&snap_bytes).expect("decode"), snap);

    let wave = Waveform {
        t0: Timestamp(0),
        dt: 1e-4,
        unit: Some(Symbol::new("V")),
        samples: Array::F64(
            (0..100_000)
                .map(|i| (f64::from(i) * 0.01).sin())
                .collect::<Vec<f64>>()
                .into(),
        ),
    };
    let ui = ServerMsg::UiStates(vec![(NodeId(1), Value::Waveform(Arc::new(wave)))]);
    let ui_bytes = encode(&ui);
    assert_eq!(decode::<ServerMsg>(&ui_bytes).expect("decode"), ui);

    let snap_enc = time_ns(|| {
        black_box(encode(black_box(&snap)));
    });
    let snap_dec = time_ns(|| {
        black_box(decode::<ServerMsg>(black_box(&snap_bytes)).expect("decode"));
    });
    let ui_enc = time_ns(|| {
        black_box(encode(black_box(&ui)));
    });
    let ui_dec = time_ns(|| {
        black_box(decode::<ServerMsg>(black_box(&ui_bytes)).expect("decode"));
    });
    json!({
        "what": format!("postcard: Snapshot of {NODES} nodes; UiStates with a Waveform of 100000 f64"),
        "metrics": {
            "snapshot_encode_us": metric("us", "lower", &us(snap_enc)),
            "snapshot_decode_us": metric("us", "lower", &us(snap_dec)),
            "snapshot_bytes": scalar("B", "lower", snap_bytes.len() as f64),
            "waveform_encode_us": metric("us", "lower", &us(ui_enc)),
            "waveform_decode_us": metric("us", "lower", &us(ui_dec)),
            "waveform_bytes": scalar("B", "lower", ui_bytes.len() as f64),
        },
    })
}
