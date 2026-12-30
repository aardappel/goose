// error: this return leaves f from inside a function it calls, where what its ensures clause says is not proven (§7.18)
fn f(n: i64) -> r: i64 ensures r >= 0 {
    fn stop() { return n from f; }
    if n > 0 { stop(); }
    0
}
fn main() { print(f(5)); }
