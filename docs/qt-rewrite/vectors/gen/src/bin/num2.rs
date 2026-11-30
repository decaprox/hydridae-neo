fn main() {
    for v in [1e-8f32, 1e-7, 1.5e-7, 9.9e-7, 1e-6, 1.5e-6, 1e-5, 1e12, 1e13, 1e14, 5e14, 9.9e14, 1e15, 1.5e15, 9.9e15, 1e16, 5e16, 1.0e7, 1.2345678e14, 8388608.0, 33554432.0, 3.0e10] {
        println!("{:e} | {}", v, serde_json::to_string(&v).unwrap());
    }
    println!("-- f64 around boundaries");
    for v in [9.99e14f64, 1e15, 4.5e15, 9.999999999999998e15, 1e16, 1.1e-5, 9.9e-6, 1e-5, 0.000012345] {
        println!("{:e} | {}", v, serde_json::to_string(&v).unwrap());
    }
}
