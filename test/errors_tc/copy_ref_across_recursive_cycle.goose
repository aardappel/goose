// error: calls into its recursive cycle
fn take2(a: u8[:], b: i64) -> i64 { a.len + b }

recursive fn walk(n: i64, r: u8[>..]& ) -> i64 {
    if n <= 0 { return 0; }
    take2(copy(r), walk(n - 1, r))
}

fn main() {
    var buf: u8[>..] = "hi";
    print(walk(2, buf));
}
