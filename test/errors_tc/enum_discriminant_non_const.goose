// error: constant integer expression expected for discriminant
fn f() -> i32 { 1 }

enum E {
    A = f(),
}

fn main() {}
