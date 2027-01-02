// runtime-define: GS_DEBUG=1
// A debug build's own check of the dividend (§6.3) comes before a zero
// divisor, also one that the loop fixes, whose division does not use the
// dividend.
fn total(t: i64, d: u32) -> u32 {
    var n: u32 = 0;
    for i in 2 {
        n += (t as u32)
            / d;
    }
    return n;
}
fn main() {
    print(total(7, 3));
    print(total(-1, 0));
}
