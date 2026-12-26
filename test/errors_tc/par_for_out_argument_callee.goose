// error: g writes out, which the enclosing function owns
// to_bytes(a, out) appends to out: a function that does is one that writes
// it (§11.3).
fn main() {
    var out: u8[>..] = [];
    fn g(k: i64) { let one: u8[1] = [k as u8]; to_bytes(one, out); }
    par for i in 4 { g(i); }
    var t: i64[>..] = [];
    for b in out { t.push(b); }
    print(t);
}
