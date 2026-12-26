// error: this path writes through a reference or slice loaded out of storage, into shared
// A slice that a function loads out of its argument and returns points
// where the argument's references do (§11.3): h is the iteration's own
// copy, what its slice views is shared by all of them.
struct H { s: i64[:], k: i64 }
fn view(h: H&) -> i64[:] { return h.s; }
fn main() {
    var shared: i64[>..] = [0, 0];
    var other: i64[>..] = [0, 0];
    var hs: H[>..] = [];
    for i in 4 { hs.push(H { s: shared, k: i }); }
    hs.push(H { s: other, k: 9 });
    par for i in 4 {
        var h = hs[i];
        let s = view(h);
        s[0] = s[0] * 3 + i + 1;
    }
    print(shared);
}
