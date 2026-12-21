// error: h (linear i64) is still held at this call of step
enum Shape { Circle, Square }
trusted fn make() -> linear i64 { return 1; }
trusted fn release(h: linear i64) {}
fn step(c: Shape.Circle) { return 0 from outer; }
fn step(s: Shape.Square) {}
fn outer(s: Shape, t: Shape) -> i64 {
    step(s);
    let h = make();
    step(t);
    release(h);
    return 1;
}
fn main() { print(outer(Shape.Square, Shape.Circle)); }
