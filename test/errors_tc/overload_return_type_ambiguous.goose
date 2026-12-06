// error: ambiguous call to func: multiple overloads match equally well
// Without an expected result type, overloads that rank alike on their
// arguments stay ambiguous (7.1).
fn func() -> i64 { 51 }
fn func() -> const u8[:] { "Hello World" }
fn main() {
    let a = func();
    print(a);
}
