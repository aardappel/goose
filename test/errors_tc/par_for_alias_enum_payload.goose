// error: es may alias parameter out, which the iterations of this par for write
// As par_for_alias_held_type.goose, for the payload of an enum's variant:
// the `f32[:]` written is the `ys` of one of the shapes read.
import std;
enum Shape { Ints { xs: i64[4] }, Flts { ys: f32[4] } }
var ge: Shape..[>..] = [];
var gbuf: f32[4] = [0.0, 0.0, 0.0, 0.0];
var GF: f32[:] = gbuf[..];
fn g(out: f32[:], es: const Shape..[:]) {
    par for i in out.len {
        var s: f32 = 0.0;
        for e in es { s += match e { Flts f => f.ys[i], Ints n => 0.0 }; }
        out[i] = s;
    }
}
fn main() {
    ge.push(Shape.Flts { ys: [1.0, 2.0, 3.0, 4.0] });
    ge.push(Shape.Flts { ys: [5.0, 6.0, 7.0, 8.0] });
    for &e in ge { match &e { Flts &f => { GF = f.ys[..]; }, Ints n => {} } }
    g(GF, ge);
    print(1);
}
