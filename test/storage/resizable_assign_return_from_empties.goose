// xfail: stdout-O0,O2 2 [1, 20]
// The return from outer passes through fill's assignment and leaves xs empty (§§4.4, 7.9).
fn stop() -> i64 { return from outer; }
fn fill(xs: i64[>..]&) { xs = [1, stop()]; }
fn outer(xs: i64[>..]&) { fill(xs); }
fn main() {
    var xs: i64[>..] = [10, 20, 30];
    outer(xs);
    print(xs.len, " ", xs);
}
