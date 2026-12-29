// error: cannot write through this reference: non-writable provenance
// What an iteration owns lies at the value of its index, so nothing in the
// body writes the index (§11.3), through a reference either: zeroed, every
// iteration would write a[0] as its own.
fn zero(x: i64&) { x = 0; }

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    par for i in 4 { let v = i + 1; zero(i); a[i] = v; }
    print(a);
}
