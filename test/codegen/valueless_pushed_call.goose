// xfail: invalid-c
// As valueless_pushed_block, with a call that does not return and declares no
// result (§7.3). As the argument itself, without the block, it crashes goose
// at -O0, which no marker records.
fn fail() { abort("failed"); }
fn main() {
    var v: i64[>..] = [1];
    v.push(block { fail(); });
    print(v);
}
