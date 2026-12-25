// xfail: accepts-invalid
// error: f calls into its recursive cycle
// As cycle_argument_call, with the call in a branch of the argument (§7.8).
fn use(a: i64[>..]) { print(a); }
recursive fn f(n: i64) {
    use(if n > 0 { f(n - 1); [1] } else { [2] });
}
fn main() { f(2); }
