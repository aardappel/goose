// error: is a coroutine's frame, whose state only its body writes
// A frame is written as bytes, but not verified back in: what its body
// knows of its locals at a yield no verifier establishes.
coro fn f(n: i64) yield i64 { yield n; }
fn main() {
    var fs: f[>..] = [];
    fs.push(f { 1 });
    var bytes: u8[>..] = [];
    fs.to_bytes(bytes);
    let back, ok = from_bytes<f[>..]>(bytes[..]);
    print(ok);
}
