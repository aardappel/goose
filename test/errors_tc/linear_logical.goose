// error: v is consumed on one path through this condition
trusted fn make() -> linear u64 { 9 }
trusted fn dispose(v: linear u64) -> bool { print(v); true }
fn main() {
    let v = make();
    let consumed = true && dispose(v);
    print(consumed);
    dispose(v);
}
