// xfail: stdout-O0,O2 []
// As operator_result_limited_assign, in an initializer (§4.2).
let B = [1, 2];
let G: i64[..2] = -B;
fn main() { print(G); }
