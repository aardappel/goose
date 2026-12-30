// error: branches disagree: one gives a linear value (linear u64), which moves
trusted fn make() -> linear u64 { 21 }
trusted fn close(h: linear u64) { print(h); }

fn main() {
    let h = if false { make() } else { 123 };
    close(h);
}
