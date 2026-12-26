// error: xs may alias parameter out, which the iterations of this par for write
// Two slice parameters may be one array at some call: iteration i would read
// what iteration i + 1 writes (§11.3). Declaring one of them distinct moves
// the question to the calls (distinct_same_storage.goose).
fn shift(xs: const i64[:], out: i64[:]) {
    par for &o, i in out { o = xs[(i + 1) % xs.len]; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var b: i64[>..] = [0, 0, 0, 0];
    shift(a, b);
    print(b);
}
