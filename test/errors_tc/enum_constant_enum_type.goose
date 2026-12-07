// error: constant d of enum Q has type D: a constant is an integer, a float, a bool or a u8[:] string
// An enum-typed constant is left out of v1 (docs/design/dispatch_enums.md).
enum D { N, S }
enum Q(d: D) { X(D.N), }
fn main() {}
