//! `hy-bench-mem`: heap bytes per node of a loaded engine.
//!
//! A counting global allocator measures the live heap after loading N and 2N nodes `+ 1` in a
//! chain; the slope is the cost of one node (the fixed cost of an engine cancels out). It counts
//! what the engine keeps per node: the graph definition, the node object, its inlet slots and
//! ports, the routes. It is a separate binary because the counter slows every allocation.

use std::alloc::{GlobalAlloc, Layout, System};
use std::sync::atomic::{AtomicUsize, Ordering};

use hy_bench::common::{chain_patch, load, std_registry};
use hy_engine::ClockMode;
use serde_json::json;

struct Counting;

static LIVE: AtomicUsize = AtomicUsize::new(0);

// SAFETY: forwards to the system allocator unchanged, only counting the sizes.
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        LIVE.fetch_add(layout.size(), Ordering::Relaxed);
        unsafe { System.alloc(layout) }
    }
    unsafe fn dealloc(&self, ptr: *mut u8, layout: Layout) {
        LIVE.fetch_sub(layout.size(), Ordering::Relaxed);
        unsafe { System.dealloc(ptr, layout) }
    }
    unsafe fn realloc(&self, ptr: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        LIVE.fetch_add(new_size, Ordering::Relaxed);
        LIVE.fetch_sub(layout.size(), Ordering::Relaxed);
        unsafe { System.realloc(ptr, layout, new_size) }
    }
}

#[global_allocator]
static ALLOC: Counting = Counting;

/// Live heap bytes of an engine holding `n` chained nodes, patch included: the patch is built
/// inside the measured span and moved into the engine, which keeps it as its document.
fn heap_of_engine(n: usize) -> usize {
    let registry = std_registry(); // allocated before the span; the same for every `n`
    let before = LIVE.load(Ordering::Relaxed);
    let (patch, _, _) = chain_patch(n);
    let engine = load(registry, patch, ClockMode::Virtual);
    let after = LIVE.load(Ordering::Relaxed);
    std::hint::black_box(&engine);
    after - before
}

/// Live bytes of the patch alone (graph definitions and connections).
fn heap_of_patch(n: usize) -> usize {
    let before = LIVE.load(Ordering::Relaxed);
    let (patch, _, _) = chain_patch(n);
    let after = LIVE.load(Ordering::Relaxed);
    std::hint::black_box(&patch);
    after - before
}

fn main() {
    const N: usize = 10_000;
    let per_node_patch = (heap_of_patch(2 * N) as f64 - heap_of_patch(N) as f64) / N as f64;
    let per_node_engine = (heap_of_engine(2 * N) as f64 - heap_of_engine(N) as f64) / N as f64;
    println!(
        "{:#}",
        json!({
            "what": "heap bytes per node of a loaded engine: slope between 10000 and 20000 chained `+ 1` nodes",
            "metrics": {
                "bytes_per_node": { "value": per_node_engine.round(), "unit": "B", "better": "lower" },
                "bytes_per_node_graph_only": { "value": per_node_patch.round(), "unit": "B", "better": "lower" },
            },
        })
    );
}
