// fill rebuilds build's named result when the return from build passes through it: the value in flight lands whole (§§4.4, 7.9).
fn fail(n: i64) -> i64 {
    if n > 1 { return [9, 9] from build; }
    n
}
fn fill(xs: i64[>..]&, n: i64) { xs = [1, 2, 3, fail(n)]; }
fn build(n: i64) -> i64[>..] {
    var out: i64[>..] = [10, 20, 30];
    fill(out, n);
    return out;
}

fn main() {
    var r = build(2);
    r.push(5);
    print(r.len, " ", r);
    print(build(0));
}
