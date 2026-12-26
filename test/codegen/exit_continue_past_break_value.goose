// xfail: stdout-O0,O2 [1, 2]
// Only the third break completes and gives the loop its value (§6.4):
// `continue` leaves the first two while theirs are still being built.
fn main() {
    var k = 0;
    let v: i64[>..] = loop {
        k++;
        break [k, if k < 3 { continue; } else { 99 }];
    };
    print(v);
}
