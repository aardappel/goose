// The break leaves the named result empty at its destination, and build returns what is pushed onto it after (§§4.4, 7.3).
fn build(stop: bool) -> i64[>..] {
    var out: i64[>..] = [10, 20, 30];
    loop {
        out = [1, 2, if stop { break; } else { 3 }];
        break;
    }
    out.push(7);
    return out;
}

fn main() {
    var r = build(true);
    r.push(8);
    print(r.len, " ", r);
    print(build(false));
}
