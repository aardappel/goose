// error: expected a value of type const i64[:], got f64[]
// chunk_at takes its bounds as an i64 array or slice.
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    let bounds: f64[] = [0.0, 2.0, 4.0];
    print(a.chunk_at(bounds, 0));
}
