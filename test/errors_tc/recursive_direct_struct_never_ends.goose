// error: struct S contains itself by value, so no value of it would ever end
// Each variant of O holds an S again, one of them by way of T (§3.4).
struct S { v: i32, o: O.. }
enum O { A { s: S }, B { t: T } }
struct T { s: S }
fn main() {
    var all: S[>..] = [];
    print(all.len);
}
