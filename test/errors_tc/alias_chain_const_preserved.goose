// error: cannot assign through this path
// Chained type aliases preserve `const` regardless of declaration order (§11.1, §9.5).
fn main() {
    var a: u8[2] = [1, 2];
    var s: Outer = a;
    s[0] = 99;
}

type Outer = const Inner;
type Inner = u8[:];
