// error: this return leaves f from inside a block it passes, where what its ensures clause says is not proven (§7.18)
fn each<F>(n: i64) { for i in n { F(i); } }
fn f(n: i64) -> r: i64 ensures r >= 0 {
    each(n) { i => if i > 3 { return i; } };
    0
}
fn main() { print(f(5)); }
