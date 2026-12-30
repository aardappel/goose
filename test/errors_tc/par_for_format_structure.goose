// error: format renders a P in a builder of its own, which needs a data stack
// Into a limited array, a structure is rendered in a builder on a data
// stack, which the body of a marked loop has none of (§11.3).
struct P { x: i64, y: i64 }
fn main() {
    var ps: P[>..] = [];
    for i in 4 { ps.push(P { x: i, y: i * 100 }); }
    var lens: i64[4] = [0; 4];
    par for i in 4 {
        var buf: u8[..32] = [];
        format(buf, ps[i]);
        lens[i] = buf.len;
    }
    print(lens);
}
