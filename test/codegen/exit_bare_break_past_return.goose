// xfail: stdout-O0,O2 [2]
// The break leaves the return, whose array is abandoned (§7.3), and the
// function returns only what the statement after the block builds.
fn f(c: bool) -> i64[>..] {
    block {
        return [2, if c { break; } else { 3 }];
    }
    return [9];
}
fn main() { print(f(true)); }
