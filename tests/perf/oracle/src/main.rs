//! `hy-bench NAME [--secs N] [--runs N] [--samples N] [--hyd PATH] [--dir DIR]`
//!
//! Runs one benchmark and prints its result as JSON on stdout (progress goes to stderr).

use std::path::PathBuf;

use hy_bench::{engine, protocol, ui_pipeline};

fn main() {
    let mut args = std::env::args().skip(1);
    let name = args.next().unwrap_or_else(|| usage());
    let (mut secs, mut runs, mut samples) = (30u64, 3usize, 800usize);
    let (mut hyd, mut dir) = (None::<PathBuf>, None::<PathBuf>);
    while let Some(flag) = args.next() {
        let mut value = || args.next().unwrap_or_else(|| usage());
        match flag.as_str() {
            "--secs" => secs = value().parse().unwrap_or_else(|_| usage()),
            "--runs" => runs = value().parse().unwrap_or_else(|_| usage()),
            "--samples" => samples = value().parse().unwrap_or_else(|_| usage()),
            "--hyd" => hyd = Some(PathBuf::from(value())),
            "--dir" => dir = Some(PathBuf::from(value())),
            _ => usage(),
        }
    }
    let result = match name.as_str() {
        "cascade-chain" => engine::cascade_chain(),
        "fanout" => engine::fanout(),
        "deep-graph" => engine::deep_graph(),
        "metro-jitter" => engine::metro_jitter(secs, runs),
        "hub-diff" => protocol::hub_diff(),
        "postcard" => protocol::postcard(),
        "ui-pipeline" => ui_pipeline::ui_pipeline(
            &hyd.unwrap_or_else(|| usage()),
            &dir.unwrap_or_else(|| usage()),
            samples,
        ),
        _ => usage(),
    };
    println!("{result:#}");
}

fn usage() -> ! {
    eprintln!(
        "usage: hy-bench cascade-chain | fanout | deep-graph | hub-diff | postcard\n\
         \x20      hy-bench metro-jitter [--secs 30] [--runs 3]\n\
         \x20      hy-bench ui-pipeline --hyd PATH --dir DIR [--samples 800]"
    );
    std::process::exit(2);
}
