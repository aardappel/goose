// error: h was consumed at
trusted fn acquire() -> linear u64 { return 1; }
trusted fn release(h: linear u64) {}

fn main() {
    var h = acquire();
    release(h);
    h <<= 1;
}
