// xfail: stdout-O0,O1,O2 true
// The left operand is a reference to a, not a copy of its elements, so the
// comparison sees what the right operand's `defer` wrote (§2), while the
// copy was complete before it (§6.6).
fn main() {
    var a: i64[>..] = [1];
    fn get() -> i64[>..]& { a }
    print(get() == ({ defer a[0] = 9; copy(a) }));
}
