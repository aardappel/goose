// error: struct S contains itself by value
struct S { v: i64, next: S }
fn main() {
    print(1);
}
