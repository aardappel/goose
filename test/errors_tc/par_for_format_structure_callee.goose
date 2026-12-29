// error: show needs a data stack for a variable-size local or temporary
// As par_for_format_structure, in a function the body calls.
struct P { count: i64 }
fn format(out: u8[>..]&, p: P&) { format(out, p.count + 1); }
fn show(p: P&) -> i64 {
    var buf: u8[..32] = [];
    format(buf, p);
    return buf.len;
}
fn main() {
    var ps: P[>..] = [];
    for i in 4 { ps.push(P { count: i * 100 }); }
    var lens: i64[4] = [0; 4];
    par for i in 4 { lens[i] = show(ps[i]); }
    print(lens);
}
