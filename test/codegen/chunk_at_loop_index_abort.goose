// par-test
// A valid partition does not guarantee a run for every iteration.
fn main() {
    var data: i32[4] = [0; 4];
    let bounds: i64[2] = [0, 4];
    print("before loop");
    par simd for k in 2 {
        let run = data.chunk_at(bounds, k);
        for &x in run { x++; }
    }
    print("not reached");
}
