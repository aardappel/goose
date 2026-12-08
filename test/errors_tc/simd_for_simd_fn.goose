// error: scale is a simd fn, whose call picks a version at run time and cannot be inlined
// A simd fn has versions of its own and a dispatch per call (§7.12), so a
// simd for body, inlined whole, cannot take one (§11.3).
simd fn scale(x: f32) -> f32 { x * 2.0 }
fn main() {
    var xs: f32[>..] = [1.0, 2.0, 3.0, 4.0];
    simd for &x in xs { x = scale(x); }
    print(xs);
}
