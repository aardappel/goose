// Per-variant constants (docs/design/dispatch_enums.md): an enum declares
// them after its name, each variant gives their values, and `x.name` reads
// the value of x's variant from a table indexed by the tag. A value is
// still its tag alone.
let G = 6.67300e-11;
let K = 7;

enum Planet(mass: f64, radius: f64, rings: bool = false) {
    Mercury(3.303e+23, 2.4397e6),
    Venus(4.869e+24, 6.0518e6),
    Earth(5.976e+24, 6.37814e6) { fn life(p) -> bool { true } },
    Saturn(5.688e+26, 6.0268e7, true),

    fn surface_gravity(p) -> f64 { G * p.mass / (p.radius * p.radius) }
    fn life(p) -> bool { false }
}

enum Coin(label: u8[:], cents: i64) {
    Penny("penny", 1),
    Nickel("nickel", 5),
    Dime("dime", 10),
    Quarter("quarter", 25),
}

// Every integer width, a float of each size, defaults, a named constant in
// an expression, and payloads in variable mode.
enum Op(sym: u8[:], arity: u8 = 2, prec: i32 = -1, big: u64 = 18446744073709551615,
        w: f32 = 0.5) {
    Num(":", 0) { val: i64 },
    Neg("-", 1, 9) { fn show(o) -> i64 { 0 - o.prec as i64 } },
    Add("+", 2, K * 2) { a: i64, b: i64 },
    Name("name", 0, 3, 5, 1.25) { text: u8[] },
    fn show(o) -> i64 { o.prec as i64 }
}

fn weigh(p: Planet&) -> f64 { p.mass }
fn viaref(o: Op..&) -> i32 { o.prec }
fn generic(x) -> u8 { x.arity }

// A variant-typed object: its own value, read after the call runs.
fn make() -> Op.Add {
    print("made");
    Op.Add { 3, 4 }
}

fn main() {
    for p in [Planet.Mercury, Planet.Venus, Planet.Earth, Planet.Saturn] {
        print(p, " ", p.surface_gravity(), " ", p.rings, " ", p.life());
    }
    let c = Coin.Dime;
    print(c.label, " ", 75 / c.cents, " ", Coin.Quarter.label);
    var e = Planet.Earth;
    print(weigh(e), " ", Planet.Saturn.rings, " ", e == Planet.Earth);

    var ops: Op..[>..] = [];
    ops.push(Op.Num { 5 });
    ops.push(Op.Add { 1, 2 });
    ops.push(Op.Name { "hello" });
    ops.push(Op.Neg);
    for o in ops {
        print(o.sym, " ", o.arity, " ", o.prec, " ", o.big, " ", o.w, " ", viaref(o), " ",
              o.show());
        match o {
            Add v => print(v.a, " ", v.sym, " ", v.prec),
            Name n => print(n.text, " ", n.sym),
            _ => {},
        }
    }
    print(make().sym);
    var f: Op.. = Op.Neg;
    print(f.sym, " ", generic(f), " ", generic(Op.Num { 1 }));
}
