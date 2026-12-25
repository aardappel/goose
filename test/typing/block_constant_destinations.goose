// A block's constant adapts at each call to the type the value goes to: a
// variable's, a parameter's, the other operand's, an element's or a further
// function's result. It takes its default type where nothing gives it one
// (§§3.1, 7.6).
fn show(x: u8) { print(x); }
fn pass<F>() -> u8 { F() }
fn each<F>(b: u8) {
    let x: u8 = F();
    let y: i8 = F();
    let z = F();
    print(x, " ", y, " ", z);
    show(F());
    print(b == F());
    var v: u16[>..] = [];
    v.push(F());
    print(v);
    let w = pass() { F() };
    print(w);
}
fn third<F>() -> f32 { F() }
fn main() {
    each(251) { ~4 };
    print(third() { 0.1 });
    print(third() { 1 });
}
