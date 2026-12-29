// error: cannot assign through this path (const, or a read-only instantiation, §9.5)
// Rendering a value follows the references it holds (§3.7): a format
// overload reached through one in the iteration's element is handed
// storage the iteration does not own, read-only (§11.3).
struct P { count: i64 }
struct E { r: P&, k: i64 }
fn format(out: u8[>..]&, p: P&) { p.count = p.count * 3 + 1; format(out, p.count); }
fn main() {
    var p = P { count: 0 };
    var es: E[>..] = [];
    for i in 4 { es.push(E { r: p, k: i }); }
    var lens: i64[4] = [0; 4];
    par for i in 4 {
        var buf: u8[..32] = [];
        format(buf, es[i]);
        lens[i] = buf.len;
    }
    print(p.count, " ", lens);
}
