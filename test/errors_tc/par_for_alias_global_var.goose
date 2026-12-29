// error: whatever is distinct (§7.1), so pass weights as a parameter
// The same of a `var` global, which `const` is no answer for
// (par_for_alias_global_let.goose).
var weights: f32[>..] = [0.5, 0.25, 0.125, 0.125];
fn blend(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len && weights.len == 4);
    par for i in out.len { out[i] = xs[i] * weights[(i + 1) & 3]; }
}
fn main() {
    var a: f32[>..] = [1.0, 2.0, 3.0, 4.0];
    var b: f32[>..] = [0.0, 0.0, 0.0, 0.0];
    blend(b, a);
    print(b[0]);
}
