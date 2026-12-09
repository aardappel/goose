// The return from build is caught while build rebuilds its named result: the caught value lands over it whole (§§4.4, 7.9).
fn fail(n: i64) -> i64 {
    if n > 1 { return [9, 9] from build; }
    n
}
fn build(n: i64) -> i64[>..] {
    var out: i64[>..] = [10, 20, 30];
    out = [1, 2, 3, fail(n)];
    return out;
}

fn main() {
    var r = build(2);
    r.push(5);
    print(r.len, " ", r);
    print(build(0));
}
