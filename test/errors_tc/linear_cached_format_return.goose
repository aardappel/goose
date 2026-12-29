// error: h (linear i64) is still held at this call of format
struct Value { n: i64 }
trusted fn make() -> linear i64 { return 1; }
trusted fn release(h: linear i64) {}
fn format(out: u8[>..]&, v: Value) { if v.n == 2 { return 0 from outer; } }
fn outer() -> i64 {
    print(Value { 1 });
    let h = make();
    print(Value { 2 });
    release(h);
    return 1;
}
fn main() { print(outer()); }
