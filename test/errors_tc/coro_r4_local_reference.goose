// error: lives across this yield and refers to buf, a local of the coroutine
// A local's slot in the frame is loaded afresh by each resume, so no
// reference to a local outlasts a yield (R4).
coro fn f(n: i64) yield i64 {
    var buf: u8[16] = [0; 16];
    let s = buf[..4];
    yield n;
    print(s.len);
}
fn main() { var x = f { 1 }; resume(x); }
