fn main() {
    let f64s: Vec<f64> = vec![0.0, -0.0, 1.0, -1.0, 0.5, 2.0, 100.0, 123456789.125, 0.1, 0.1 + 0.2, 1.0 / 3.0,
        1e-4, 1.5e-4, 9.9e-5, 1e-5, 1.5e-5, 9.5e-6, 1e-6, 1.5e-6, 1e-7, 2.5e-10, 5e-324,
        1e15, 9.9e15, 1e16, 1.5e16, 1.2345678901234568e17, 1e21, 1e22, 1e100, 1.7976931348623157e308, -1e16, -1e-7];
    println!("# f64: value | debug | display | json");
    for v in &f64s {
        println!("{:e} | {:?} | {} | {}", v, v, v, serde_json::to_string(v).unwrap());
    }
    let f32s: Vec<f32> = vec![0.0, 0.1, 40.0, 1e-5, 1e-6, 1e15, 1e16, 16777217.0, 3.4e38, 1.17549435e-38, 0.3333333, 100.5];
    println!("# f32: value | json");
    for v in &f32s { println!("{:e} | {}", v, serde_json::to_string(v).unwrap()); }
    println!("# f32 as f64 (Array::F32 element in to_string) | debug");
    for v in &[0.1f32, 0.5, 40.0] { let d = f64::from(*v); println!("{:e} | {:?}", v, d); }
}
