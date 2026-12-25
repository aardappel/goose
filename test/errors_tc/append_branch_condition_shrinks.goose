// xfail: accepts-invalid
// error: cannot pop xs
// As append_block_shrinks_before_call, with the shrink in the condition of
// the `if` that gives the value (§4.2).
fn make(n: i64) -> i64[>..] { return [n, 8]; }
fn main() {
    var xs: i64[>..] = [1, 2];
    xs.append(if xs.pop() == 2 { make(7) } else { make(9) });
    print(xs);
}
