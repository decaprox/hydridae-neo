//! `bench_ui_pipeline`: slider → `+ 1` → display through a real `hyd serve` on localhost.
//!
//! A client connects over WebSocket (postcard frames, protocol v5), moves the slider
//! (`WidgetInput`) and waits for the `UiStates` message that carries the display's new value. The
//! pause between samples is pseudo-random, so the samples are spread evenly over the phase of the
//! server's 16 ms flush tick and 33 ms widget-state period.

use std::io::{BufRead, BufReader};
use std::path::Path;
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

use futures_util::{SinkExt, StreamExt};
use hy_core::Value;
use hy_protocol::{ClientMsg, Hello, PROTOCOL_VERSION, Request, Role, ServerMsg, decode, encode};
use serde_json::{Value as Json, json};
use tokio_tungstenite::tungstenite::Message;

use crate::common::{metric, percentile, scalar};

const PATCH: &str = r#"{
  "format": "hydridae.patch", "version": 1, "meta": {"name": "ui-pipeline"},
  "nodes": [
    {"id": 1, "type": "slider", "args": [], "attrs": {"min": 0, "max": 100000}, "pos": [0, 0]},
    {"id": 2, "type": "+", "args": [1], "pos": [0, 50]},
    {"id": 3, "type": "display", "args": [], "pos": [0, 100]}
  ],
  "connections": [
    {"from": [1, 0], "to": [2, 0], "order": 0},
    {"from": [2, 0], "to": [3, 0], "order": 0}
  ]
}"#;

struct Server {
    child: Child,
    port: u16,
}

impl Drop for Server {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
    }
}

fn start_server(hyd: &Path, dir: &Path) -> Server {
    std::fs::write(dir.join("ui-pipeline.hyp"), PATCH).expect("write patch");
    let mut child = Command::new(hyd)
        .current_dir(dir)
        .args(["serve", "ui-pipeline.hyp", "--listen", "127.0.0.1:0", "--root", "."])
        .stdout(Stdio::null())
        .stderr(Stdio::piped())
        .spawn()
        .expect("start hyd serve");
    let stderr = child.stderr.take().expect("stderr");
    let mut port = None;
    for line in BufReader::new(stderr).lines() {
        let line = line.expect("read hyd stderr");
        if let Some(rest) = line.split("ws://127.0.0.1:").nth(1) {
            port = rest.split_whitespace().next().and_then(|p| p.parse().ok());
            break;
        }
    }
    // The pipe is closed with `child`; the server only prints warnings later.
    Server {
        child,
        port: port.expect("hyd serve did not report its port"),
    }
}

/// A tiny deterministic generator for the pauses between samples.
struct Lcg(u64);

impl Lcg {
    fn next(&mut self) -> u64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        self.0 >> 33
    }
}

async fn measure(port: u16, warmup: usize, samples: usize) -> Vec<f64> {
    let (mut ws, _) = tokio_tungstenite::connect_async(format!("ws://127.0.0.1:{port}"))
        .await
        .expect("connect");
    let send = |m: ClientMsg| Message::Binary(encode(&m).into());
    ws.send(send(ClientMsg::Hello(Hello {
        protocol: PROTOCOL_VERSION,
        client: "hy-bench".to_owned(),
        token: None,
        role: Role::Editor,
    })))
    .await
    .expect("hello");

    let (slider, display) = loop {
        let Some(Ok(Message::Binary(b))) = ws.next().await else {
            panic!("connection closed before Welcome");
        };
        if let ServerMsg::Welcome(w) = decode::<ServerMsg>(&b).expect("decode") {
            assert_eq!(w.role, Role::Editor);
            let id = |ty: &str| {
                w.snapshot
                    .nodes
                    .iter()
                    .find(|n| n.ty == ty)
                    .unwrap_or_else(|| panic!("no {ty} in the snapshot"))
                    .id
            };
            break (id("slider"), id("display"));
        }
    };

    let mut rng = Lcg(42);
    let mut latencies = Vec::with_capacity(samples);
    for i in 0..warmup + samples {
        tokio::time::sleep(Duration::from_micros(rng.next() % 40_000)).await;
        let sent = f64::from(i32::try_from(i % 90_000).expect("small")) + 0.5;
        let t = Instant::now();
        ws.send(send(ClientMsg::Request {
            id: i as u64,
            req: Request::WidgetInput {
                node: slider,
                value: Value::Float(sent),
            },
        }))
        .await
        .expect("send");
        let latency = 'wait: loop {
            let msg = tokio::time::timeout(Duration::from_secs(5), ws.next())
                .await
                .expect("no UiStates within 5 s");
            let Some(Ok(Message::Binary(b))) = msg else {
                panic!("connection closed");
            };
            if let ServerMsg::UiStates(states) = decode::<ServerMsg>(&b).expect("decode") {
                let now = t.elapsed();
                for (id, v) in states {
                    if id == display && v.as_f64() == Some(sent + 1.0) {
                        break 'wait now;
                    }
                }
            }
        };
        if i >= warmup {
            latencies.push(latency.as_secs_f64() * 1e3);
        }
    }
    latencies
}

pub fn ui_pipeline(hyd: &Path, dir: &Path, samples: usize) -> Json {
    let server = start_server(hyd, dir);
    let rt = tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .expect("runtime");
    let lat = rt.block_on(measure(server.port, 50, samples));
    let med = percentile(&lat, 50.0);
    let p95 = percentile(&lat, 95.0);
    let p99 = percentile(&lat, 99.0);
    let max = lat.iter().copied().fold(0.0, f64::max);
    json!({
        "what": format!("slider → `+ 1` → display through `hyd serve` on 127.0.0.1 (release build), {samples} samples with random 0..40 ms pauses; latency = WidgetInput sent → UiStates with the new display value received"),
        "metrics": {
            "latency_ms_p50": scalar("ms", "lower", med),
            "latency_ms_p95": scalar("ms", "lower", p95),
            "latency_ms_p99": scalar("ms", "lower", p99),
            "latency_ms_max": scalar("ms", "lower", max),
            "latency_ms_p95_blocks": metric("ms", "lower", &block_p95(&lat)),
        },
    })
}

/// p95 of five consecutive blocks of samples: how stable the p95 is within one run.
fn block_p95(lat: &[f64]) -> Vec<f64> {
    lat.chunks(lat.len().div_ceil(5))
        .map(|c| percentile(c, 95.0))
        .collect()
}
