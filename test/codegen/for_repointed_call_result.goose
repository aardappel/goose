// xfail: stdout-O1,O2 [1, 9]
// The path to the sequence starts at the reference pick returned, a copy that
// binding r anew leaves alone (§§4.1, 6.5).
fn main() {
    var a: i64[>..] = [1, 2];
    var b: i64[>..] = [8, 9];
    var r .= a;
    fn pick() -> i64[>..]& { return r; }
    var seen: i64[>..] = [];
    for x in pick() {
        r .= b;
        seen.push(x);
    }
    print(seen);
}
