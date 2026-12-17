// error: cannot clear buf on leaving the block (the defer at
// A break runs the defer, which clears buf after h was given a view of it;
// h is read after the block (§5.1, §6.6, #588).
struct Hold { s: u8[:] }

fn main() {
    var a:   u8[>..] = [7, 7, 7];
    var buf: u8[>..] = [];
    buf.append("abc");
    var h = Hold { s: a[..] };
    let n = block {
        defer buf.clear();
        h.s = buf[..];
        break h.s.len;
    };
    buf.append("XY");
    print(n, " ", h.s);
}
