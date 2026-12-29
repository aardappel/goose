// error: run writes parameter out, which the enclosing function owns
// As par_for_nested_fn_writes_parameter, for a block run by a function the
// body calls.
fn run<F>() { F(); }

fn fill(out: i64[:]) {
    par for i in 4 { run() { let s = out[..]; s[0] = i + 1; } }
}

fn main() {
    var a: i64[>..] = [0, 0, 0, 0];
    fill(a);
    print(a);
}
