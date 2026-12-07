// error: constant a of enum P is a value its variant gives, not storage: it cannot be assigned or referenced
// error: cannot pass i64 as i64&
// A per-variant constant is read, never written.
enum P(a: i64) { X(1), }
fn inc(n: i64&) { n += 1; }
fn main() {
    var p = P.X;
    p.a = 2;
}
fn g() {
    var p = P.X;
    inc(p.a);
}
