// xfail: invalid-c
// A call that does not return may be the value of a block (§7.3), here of the
// element to push.
fn stop() -> i64 { abort("stopped"); }
fn main() {
    var v: i64[>..] = [1];
    v.push(block { stop() });
    print(v);
}
