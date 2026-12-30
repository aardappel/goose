// error: an array fill of 0 elements would drop a linear value
trusted fn acquire() -> linear u64 { return 1; }

fn main() {
    var handles: (linear u64)[..3] = [acquire(); 0];
}
