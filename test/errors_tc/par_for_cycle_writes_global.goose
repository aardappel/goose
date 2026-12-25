// error: f3 writes G, which the enclosing program owns
// The members of a recursive cycle reach one another, so what one does,
// each does (§11.3): f3 reaches f1's write of G through f2.
var G: i64[>..] = [0, 0, 0, 0];

recursive fn f1(n: i64) {
    if n > 0 { f2(n - 1); }
    G[0] = G[0] * 3 + n;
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
    print(G);
}
