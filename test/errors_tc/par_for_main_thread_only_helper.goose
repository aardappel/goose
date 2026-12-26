// error: magnitude requires the main thread, but an iteration of a par simd for may run on another thread
// Calling through a helper still reaches the package's native code (§11.3).
import mainonly from "../packages/pkgs/mainonly";
fn magnitude(x: f64) -> f64 { mainonly::root(x * x) }
fn main() {
    var a: f64[4] = [0.0; 4];
    par simd for i in a.len { a[i] = magnitude(i * 1.0); }
    print(a);
}
