// xfail: invalid-c
// As valueless_pushed_block, for the value that `resize` fills with (§7.3).
fn main() {
    var v: i64[>..] = [1];
    print("before");
    v.resize(3, block { return; });
    print(v);
}
