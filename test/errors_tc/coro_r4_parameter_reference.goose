// error: refers to buf, a parameter of the coroutine
// A parameter held by value is the frame's field, read out again by each
// resume: a reference to it does not outlast a yield either (R4).
coro fn f(buf: u8[16]) yield i64 {
    let s = buf[..4];
    yield 1;
    print(s.len);
}
fn main() { var x = f { [0; 16] }; resume(x); }
