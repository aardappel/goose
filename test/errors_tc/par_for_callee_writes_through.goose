// error: cannot write through this reference: non-writable provenance
// A captured array handed to a callee is handed read-only; a writable
// instantiation needs the iteration's own chunk or element (§11.3).
fn fill(xs: i64[:], v: i64) { for &x in xs { x = v; } }
fn main() {
    var out: i64[>..] = [0, 0, 0, 0];
    par for i in 4 { fill(out, i); }
    print(out);
}
