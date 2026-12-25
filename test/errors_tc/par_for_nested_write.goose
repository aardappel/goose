// error: out is written at the index of this simd for, which is inside a par for
// The inner loop's iterations each own the element at their index, of one
// array for all of them: written into an array the outer loop captures,
// every iteration of the outer loop, on its own thread, writes all of it
// (§11.3). A chunk of `out` per row, taken ahead of the inner loop, is the
// row's own (test/codegen/par_for_nested.goose).
fn fill(out: i64[:], h: i64) {
    par for j in h {
        simd for i in out.len { out[i] = j; }
    }
}
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    fill(a, 8);
    print(a);
}
