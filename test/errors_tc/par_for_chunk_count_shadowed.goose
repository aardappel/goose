// error: a is chunked as chunk(cnt()) in two places of this par for
// The same text is the same partition only where it is of names alone
// (§11.3): here two functions called cnt give two counts, and the chunks
// of the two partitions overlap.
fn main() {
    var a: i64[>..] = [0, 0, 0, 0, 0, 0, 0, 0];
    par for i in 2 {
        fn cnt() -> i64 { return 2; }
        let c1 = a.chunk(i, cnt());
        fn cnt() -> i64 { return 4; }
        let c2 = a.chunk(i, cnt());
        for &x in c1 { x = x * 10 + i + 1; }
        for &x in c2 { x = x * 10 + i + 5; }
    }
    print(a);
}
