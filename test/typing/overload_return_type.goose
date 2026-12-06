// A call site's expected result type chooses among overloads that its
// arguments rank alike (7.1): the candidate whose declared result is that
// type, before one that only adapts to it.

fn pick() -> i64 { 1 }
fn pick() -> const u8[:] { "text" }

fn exact() -> i64 { 10 }
fn exact() -> i32 { 20 }

fn widen() -> i32 { 30 }
fn widen() -> const u8[:] { "slice" }

fn ratio() -> f32 { 0.5 }
fn ratio() -> f64 { 0.25 }

fn takes(x: i64) -> i64 { x + 1 }
fn returns() -> i64 { pick() }

struct Box { value: i64 }

let global: i64 = pick();

fn main() {
    let a: i64 = pick();
    let s: const u8[:] = pick();
    print(a, " ", s, " ", global);
    // An exact result beats an adapting one, and an integer result adapts
    // where a slice does not.
    let e: i64 = exact();
    let w: i64 = widen();
    print(e, " ", w);
    // Either float width is exact for its own destination.
    let narrow: f32 = ratio();
    let wide: f64 = ratio();
    print(narrow, " ", wide);
    // An argument of a call with one candidate is a destination too, as a
    // return, a field, an array element and a branch are.
    print(takes(pick()), " ", returns());
    let box = Box { value: pick() };
    let xs: i64[2] = [pick(), 2];
    let branch: i64 = if true { pick() } else { 0 };
    print(box.value, " ", xs[0], " ", branch);
}
