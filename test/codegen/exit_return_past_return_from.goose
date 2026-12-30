// xfail: stdout-O0 [1, 7, 8]
// The inner return leaves g before the value of `return ... from w` is
// complete, so that return does not happen: the part built for it is abandoned
// (§§7.3, 7.9), and w goes on with 5.
fn g(c: bool) -> i64 {
    return [7, 8, if c { return 5; } else { 2 }] from w;
}
fn w(c: bool) -> i64[>..] { return [1, g(c), 3]; }
fn main() { print(w(true)); }
