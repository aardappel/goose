// error: root requires the main thread, but an iteration of a par for may run on another thread
// A package's thread restriction applies to its pure externs too (§11.3).
import mainonly from "../packages/pkgs/mainonly";
fn main() {
    var a: f64[4] = [0.0; 4];
    par for i in a.len { a[i] = mainonly::root(i * 1.0); }
    print(a);
}
