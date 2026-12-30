// error: mid writes
// As par_for_call_result_bound, in a function the body calls: the write
// through the returned slice is a write of what the holder was read out
// of.
struct H { s: i64[:], k: i64 }
var SHARED: i64[>..] = [0, 0];
var HS: H[>..] = [];
fn view(h: H&) -> i64[:] { return h.s; }
fn mid(k: i64) { var h = HS[0]; let s = view(h); s[0] = s[0] * 3 + k; }
fn main() {
    HS.push(H { s: SHARED, k: 0 });
    par for i in 4 { mid(i + 1); }
    print(SHARED);
}
