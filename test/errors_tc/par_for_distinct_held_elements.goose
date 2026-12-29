// error: parameter out of shift is distinct, but this call may hand it storage that vs holds a reference or slice into
// As par_for_distinct_held_slot, for the slices in the elements a slice
// views.
fn shift(out: distinct i64[:], vs: const i64[:][:]) {
    par for &o, i in out { o = vs[0][(i + 1) % vs[0].len] + 1; }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var vs: const i64[:][>..] = [];
    vs.push(a);
    shift(a, vs);
    print(a);
}
