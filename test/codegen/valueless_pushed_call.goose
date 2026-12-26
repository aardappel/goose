// As valueless_pushed_block, with a call that does not return and declares no
// result, as the argument itself (§7.3).
fn fail() { abort("failed"); }
fn main() {
    var v: i64[>..] = [1];
    v.push(fail());
    print(v);
}
