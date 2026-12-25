// xfail: typecheck expected a value of type u8, got i64
// Constants that a block gives through the branches of an `if` adapt as one
// written directly does (§§6.4, 7.6).
fn narrow<F>() -> u8 { F() }
fn main() {
    let c = true;
    print(narrow() { if c { ~4 } else { 5 } });
}
