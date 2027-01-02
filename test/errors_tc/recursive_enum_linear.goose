// error: field r of variant E.Two holds a linear value
// As in any other enum (§5.5), also in one that holds itself (§3.4).
enum E { Nil, Two { l: E..[], r: linear u8[:] } }
fn main() {
    let e: E.. = E.Nil;
    print(e);
}
