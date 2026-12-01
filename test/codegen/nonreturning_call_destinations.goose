// all-levels: a call that does not return fits any destination, whatever result type it
// declares, and nothing is stored there (§7.3).
struct Pair { x: i64, y: i64 }
struct Big { v: i64[64] }
enum Shape { Dot, Box }
fn stopped() -> Pair { abort("stop"); }
fn stopped_big() -> Big { abort("stop"); }
fn stopped_text() -> u8[] { abort("stop"); }
fn pair(d: Shape.Dot) -> Pair { abort("dot"); }
fn pair(b: Shape.Box) -> Pair { abort("box"); }

fn declare(ok: bool) -> i64 {
    if ok { return 1; }
    let value: i64 = stopped();
    return value;
}
fn assign(ok: bool) -> i64 {
    var v = 2;
    if !ok { v = stopped(); }
    return v;
}
fn give(ok: bool) -> i64 {
    if ok { return 3; }
    return stopped();
}
fn branch(ok: bool) -> i64 { if ok { 4 } else { stopped() } }
fn big(ok: bool) -> i64 {
    if ok { return 5; }
    let value: i64 = stopped_big();
    return value;
}
fn text(ok: bool) -> Pair {
    if ok { return Pair { x: 6, y: 0 }; }
    return stopped_text();
}
fn tail(ok: bool) -> i64 {
    if ok { return 7; }
    stopped()
}
fn bytes(ok: bool) -> u8[] {
    if ok { return str("8"); }
    stopped()
}
fn dispatched(s: Shape, ok: bool) -> i64 {
    if ok { return 9; }
    let v: i64 = pair(s);
    return v;
}
fn outer(n: i64) -> i64 {
    fn done() -> Pair { return n * 10 from outer; }
    if n > 2 {
        let x: i64 = done();
        return x;
    }
    return n;
}

fn main() {
    print(declare(true), assign(true), give(true), branch(true), big(true), text(true).x,
          tail(true), bytes(true), dispatched(Shape.Box {}, true), " ", outer(1), " ", outer(5));
}
