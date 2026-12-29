// error: f3 reads G, which is storage the iterations of this par for write
// As par_for_cycle_writes_global, for a read of what the iterations write.
var G: i64[4] = [1, 2, 3, 4];

recursive fn f1(n: i64) -> i64 {
    var t = 0;
    if n > 0 { t = f2(n - 1); }
    return t + G[n % 4];
}
recursive fn f2(n: i64) -> i64 {
    var t = 0;
    if n > 0 { t = f3(n - 1); }
    if n > 5 { t += f1(n - 6); }
    return t;
}
recursive fn f3(n: i64) -> i64 {
    if n > 0 { return f2(n - 1); }
    return 0;
}

fn main() {
    print(f1(0));
    par for i in 4 { G[i] = f3(i + 8); }
    print(G);
}
