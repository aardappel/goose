// A yield keeps what was written so far of an array filled in place, which a
// later resume fills further and reads (§4.4, coroutines.md R3).
coro fn squares(n: i64) -> i64 {
    var a: i64[4];
    for i in 4 {
        a[i] = n * i * i;
        yield a[i];
    }
    var b: i64[2];
    b[0] = a[1];
    yield b[0];
    b[1] = a[3];
    yield b[0] + b[1];
    yield a[0] + a[1] + a[2] + a[3];
    return 0;
}
fn main() {
    var c = squares { 3 };
    for i in 7 { print(c.resume()); }
}
