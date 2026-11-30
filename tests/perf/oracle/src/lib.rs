//! Benchmarks of the Rust oracle (docs/qt-rewrite/08-testing-conformance.md §7).
//!
//! Every benchmark returns one JSON object: `{ "metrics": { name: { value, unit, better, ... } },
//! ... }`. `value` is the median of several samples; `samples` lists them all. The names of the
//! benchmarks are the ones the C++ port will use (`bench_cascade_chain`, ...).

pub mod common;
pub mod engine;
pub mod protocol;
pub mod ui_pipeline;
