// xfail: stdout-O0,O2 [2]
// An operator's array constructs an array of another kind as a variable does
// (§4.2), so the assignment sets the length of a too.
fn main() {
    let b = [1, 2];
    var a: i64[..2] = [9];
    a = b + b;
    print(a);
}
