// parse-only: an enum's constants and its variants' values dump back in
// place, before a variant's block (docs/design/dispatch_enums.md). A
// variant may leave `ordinal` off, which has no default.
enum Planet(mass: f64, radius: f64, rings: bool = false) {
    Mercury(3.303e+23, 2.4397e6),
    Earth(5.976e+24, 6.37814e6) { fn life(p) -> bool { true } },
    Saturn(5.688e+26, 6.0268e7, true),
    fn life(p) -> bool { false }
}
enum Op(sym: u8[:], arity: u8 = 2) {
    Num(":", 0) { val: i64 },
    Add("+") { a: i64, b: i64 },
}
enum Empty() { A, B }
enum Flag(on: bool = true) { A, B(false) }
enum Status(ordinal: u16, label: u8[:] = "") { Ok(200, "ok"), Gone }
