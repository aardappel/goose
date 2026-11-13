// error: yields while non-fixed-size local buf
// A suspended coroutine keeps no data stack (coroutines.md R1): a local of a
// size not fixed may not be in scope at a yield.
coro fn f(n: i64) yield i64 {
    var buf: u8[>..] = [];
    buf.push('a');
    yield n;
    print(buf.len);
}
fn main() { var x = f { 1 }; resume(x); }
