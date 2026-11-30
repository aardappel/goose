// xfail: accepts-invalid
// error: cannot clear nodes while saved is still used
// The function passed to invoke reads saved after the clear (§§5.1, 7.6).
fn invoke<F>() -> i64 { F() }

fn main() {
    var nodes: i64[>..] = [42];
    let saved .= nodes[0];
    fn it() -> i64 { saved }
    nodes.clear();
    print(invoke(it));
}
