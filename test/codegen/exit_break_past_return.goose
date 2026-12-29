// xfail: stdout-O0,O2 [1, 5]
// The break gives the block its value (§6.4) and abandons the array the inner
// return was building (§7.3); the outer literal goes on after it.
fn f(c: bool) -> i64[>..] {
    return [1, block { return [7, if c { break 5; } else { 8 }]; }, 6];
}
fn main() { print(f(true)); }
