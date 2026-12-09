// A dispatched call runs one of its cases (§8.2), so the cases are
// alternatives, as a match's arms are: each finds the variables outside it
// as the arguments leave them, and after the call a variable is assigned
// where every case that returns assigns it (§§4.4, 7.5).
enum Shape { Circle { r: i64 }, Square { s: i64 }, Point }

fn every(s: Shape) {
    let size: i64;
    fn measure(c: Shape.Circle) { size = c.r * 2; }
    fn measure(q: Shape.Square) { size = q.s; }
    fn measure(p: Shape.Point) { size = 0; }
    measure(s);
    print(size);
}

// A case that never returns to the call assigns nothing after it.
fn aborting(s: Shape) {
    let size: i64;
    fn measure(c: Shape.Circle) { size = c.r * 2; }
    fn measure(q: Shape.Square) { size = q.s; }
    fn measure(p: Shape.Point) { abort("a point has no size"); }
    measure(s);
    print(size);
}

// Nor does one that returns from the function around it.
fn leaving(s: Shape) -> i64 {
    var size: i64;
    fn measure(c: Shape.Circle) { size = c.r; }
    fn measure(q: Shape.Square) { return q.s * 10 from leaving; }
    fn measure(p: Shape.Point) { size = 0; }
    measure(s);
    return size + 1;
}

// Every case finds the `let` the arguments assigned assigned, and one that
// another case assigns unassigned.
fn ordered(s: Shape) {
    let k: i64;
    let some: i64;
    fn pick(c: Shape.Circle, n: i64) { some = n + k; }
    fn pick(q: Shape.Square, n: i64) { print("square ", n + k); }
    fn pick(p: Shape.Point, n: i64) { some = n; }
    pick(block { k = 5; s }, k);
    print(k);
}

// A case assigns a `var` where each of its own paths does.
fn branches(s: Shape, flag: bool) -> i64 {
    var n: i64;
    fn pick(c: Shape.Circle) { if flag { n = c.r; } else { n = -c.r; } }
    fn pick(q: Shape.Square) { n = q.s; }
    fn pick(p: Shape.Point) { n = 1; }
    pick(s);
    return n;
}

fn main() {
    every(Shape.Circle { r: 3 });
    every(Shape.Square { s: 4 });
    every(Shape.Point {});
    aborting(Shape.Circle { r: 5 });
    aborting(Shape.Square { s: 6 });
    print(leaving(Shape.Circle { r: 2 }), " ", leaving(Shape.Square { s: 3 }), " ",
          leaving(Shape.Point {}));
    ordered(Shape.Circle { r: 1 });
    ordered(Shape.Square { s: 1 });
    print(branches(Shape.Circle { r: 9 }, false), " ", branches(Shape.Square { s: 4 }, true));
}
