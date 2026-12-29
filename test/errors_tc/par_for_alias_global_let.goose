// error: so declare WEIGHTS const if nothing writes it, pass WEIGHTS as a parameter
// A parameter may be a view of a global, a `let` one too, whose contents a
// view writes as it does a `var`'s: `blend(WEIGHTS, xs)` is a call. `distinct`
// is checked between the arguments of a call and says nothing of a global the
// body names, so what tells the two apart is `const` on the global, or the
// global as a parameter (§11.3).
let WEIGHTS: f32[4] = [0.5, 0.25, 0.125, 0.125];
fn blend(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    par for i in out.len { out[i] = xs[i] * WEIGHTS[(i + 1) & 3]; }
}
fn main() {
    var a: f32[>..] = [1.0, 2.0, 3.0, 4.0];
    var b: f32[>..] = [0.0, 0.0, 0.0, 0.0];
    blend(b, a);
    print(b[0]);
}
