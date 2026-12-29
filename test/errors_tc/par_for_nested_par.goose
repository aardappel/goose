// error: out is written at the index of this par for, which is inside a par for
// As par_for_nested_write.goose, with a `par for` inside.
fn fill(out: i64[:], h: i64) {
    par for j in h {
        par for i in out.len { out[i] = j; }
    }
}
fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    fill(a, 8);
    print(a);
}
