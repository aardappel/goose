// xfail: invalid-c
// As valueless_pushed_block, for the right-hand side of `+=` (§7.3).
fn main() {
    var n = 1;
    print("before");
    n += block { return; };
    print(n);
}
