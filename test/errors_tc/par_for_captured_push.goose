// error: cannot .push through a non-writable value
// A captured array is read-only in the body (§11.3): growing it would race.
fn main() {
    var out: i64[>..] = [];
    par for i in 4 { out.push(i); }
    print(out);
}
