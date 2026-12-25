// error: f3 prints: the iterations of a par for have no effect but their writes
// As par_for_cycle_writes_global, for an effect.
recursive fn f1(n: i64) {
    if n > 0 { f2(n - 1); }
    print(n);
}
recursive fn f2(n: i64) {
    if n > 0 { f3(n - 1); }
    if n > 5 { f1(n - 6); }
}
recursive fn f3(n: i64) {
    if n > 0 { f2(n - 1); }
}

fn main() {
    f1(0);
    par for i in 4 { f3(i + 8); }
}
