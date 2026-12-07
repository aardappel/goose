// Functions declared in an enum (docs/design/dispatch_enums.md): a variant's
// own in its block, and a default at the enum's level for every variant
// without one. A call with the enum dispatches on the tag (§8.2).
import math;

enum Operation {
    Plus   { fn apply(op, x: f64, y: f64) -> f64 { x + y } },
    Minus  { fn apply(op, x: f64, y: f64) -> f64 { x - y } },
    Modulo {
        fn apply(op, x: f64, y: f64) -> f64 { x % y }
        fn invertible(op) -> bool { false }
    },

    fn invertible(op) -> bool { true }
}

// Payloads beside functions, a default calling other functions of the
// value (resolved for each variant), and a case declared outside the enum,
// which takes precedence over the default as a block's would.
enum Shape {
    Circle {
        r: f64,
        fn area(s) -> f64 { PI * s.r * s.r }
        fn name(s) -> u8[:] { "circle" }
    },
    Rect {
        w: f64, h: f64,
        fn area(s) -> f64 { s.w * s.h }
    },
    Dot,

    fn area(s) -> f64 { 0.0 }
    fn name(s) -> u8[:] { "shape" }
    fn twice(s) -> f64 { s.area() * 2.0 }
}

fn name(s: Shape.Rect) -> u8[:] { if s.w == s.h { "square" } else { "rect" } }

// The same name for another type: the default is no candidate for it.
fn name(x: i64) -> u8[:] { "int" }

// A default and outside cases alone, no function in a block.
enum Dir { North, East, South, West, fn vertical(d) -> bool { false } }
fn vertical(d: Dir.North) -> bool { true }
fn vertical(d: Dir.South) -> bool { true }

// Variable mode: the cases get the payload by value or by reference.
enum Mark {
    Label { text: u8[varint], fn size(m) -> i64 { m.text.len } },
    Circle { r: f64 },
    Dot,
    fn size(m) -> i64 { 1 }
}

fn main() {
    for op in [Operation.Plus, Operation.Minus, Operation.Modulo] {
        print(op, " ", op.apply(7.0, 2.0), " ", op.invertible());
    }

    var shapes: Shape[>..] = [];
    shapes.push(Shape.Circle { r: 1.0 });
    shapes.push(Shape.Rect { w: 2.0, h: 3.0 });
    shapes.push(Shape.Rect { w: 2.0, h: 2.0 });
    shapes.push(Shape.Dot);
    for s in shapes { print(s.name(), " ", s.area(), " ", s.twice()); }
    let c = Shape.Circle { r: 2.0 };
    print(c.name(), " ", c.twice(), " ", name(5));

    for d in [Dir.North, Dir.East, Dir.South, Dir.West] { print(d, " ", d.vertical()); }

    var marks: Mark..[>..] = [];
    marks.push(Mark.Label { text: "hello" });
    marks.push(Mark.Circle { r: 2.0 });
    marks.push(Mark.Dot);
    for m in marks { print(m.size()); }
}
