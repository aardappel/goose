// The return abandons the named result's new contents, and its own value lands at the destination whole (§§4.4, 7.3).
fn build(stop: bool) -> i64[>..] {
    var out: i64[>..] = [10, 20, 30];
    out = [1, 2, 3, if stop { return [9]; } else { 4 }];
    return out;
}

fn main() {
    var r = build(true);
    r.push(5);
    print(r.len, " ", r);
    print(build(false));
}
