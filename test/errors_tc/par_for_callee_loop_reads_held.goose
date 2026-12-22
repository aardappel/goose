// error: total reads through a reference or slice loaded out of storage, into a
// A for loop over slices loads each of them (§11.3): the nested function
// reads a through the slices in rows while the iterations write it.
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    let rows: (const i64[:])[2] = [a[..2], a[2..]];
    fn total() -> i64 { var t = 0; for s in rows { for x in s { t += x; } } return t; }
    par for i in 4 { a[i] = total() + i; }
    print(a);
}
