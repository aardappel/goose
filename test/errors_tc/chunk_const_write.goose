// error: cannot assign through this path (const, or a read-only instantiation
// A chunk of a read-only view is read-only, as a slice of it is (§9.5).
fn main() {
    var buf: i64[>..] = [1, 2, 3, 4];
    let a: const i64[:] = buf;
    let part = a.chunk(1, 2);
    part[0] = 9;
    print(buf);
}
