// error: parameter n of f is distinct, but its type holds no reference or slice
// distinct tells storage apart (§7.1); a value parameter has none.
fn f(n: distinct i64) -> i64 { n * 2 }
fn main() {
    print(f(1));
}
