// error: storing a reference into p, which holds a grow-shrink array
// p points into a grow-only array at the cycle's entry and into gs at the back
// edge, and is stored (§5.2, §7.8).
struct H { r: i64& }

recursive fn f(p: i64&, gs: i64[>..<]&, out: H[>..]&, n: i64) {
    if n > 0 { f(gs[0], gs, out, n - 1); return; }
    out.push(H { p });
}

fn main() {
    var x:   i64[>..]  = [5];
    var gs:  i64[>..<] = [7];
    var out: H[>..]    = [];
    f(x[0], gs, out, 1);
    gs.clear();
    print(out[0].r);
}
