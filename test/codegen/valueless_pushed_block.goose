// xfail: invalid-c
// The type of the element to push is known, so an expression that never
// completes may stand for it (§7.3).
fn main() {
    var v: i64[>..] = [1];
    print("before");
    v.push(block { return; });
    print(v);
}
