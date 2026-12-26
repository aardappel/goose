// A plain return in a function value exits the function that wrote it (§7.6),
// past the calls of its overloads on the way, and `return ... from f` exits the
// f it names (§7.9), past an f declared in a block of its own.
recursive fn go<F>(k: i64) {
    if k > 0 { go(k - 1, F); }
    F(k);
}

fn find<F>(all: bool) {
    go(2, F);
    if all { go(5, F); }
}
fn find(n: i64) -> i64 {
    find(true) { k => if k == n { return k * 10; } }
    -1
}

fn main() {
    print(find(1), " ", find(4), " ", find(9));
    fn f<F>(n: i64) -> i64 {
        F();
        n
    }
    fn stop() { return 7 from f; }
    print(f(1) {
        fn f<F>(b: bool) { go(2, F); }
        f(true) { k => if k == 1 { stop(); } }
    });
}
