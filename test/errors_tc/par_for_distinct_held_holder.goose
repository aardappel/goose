// error: parameter out of shift is distinct, but this call may hand it storage that o holds a reference or slice into
// As par_for_distinct_held_slot, two loads away: a holder of a reference
// to a holder of a slice of a.
struct Holder { s: const i64[:] }
struct Outer { h: Holder& }

fn shift(out: distinct i64[:], o: Outer) {
    par for &x, i in out { x = o.h.s[(i + 1) % o.h.s.len] + 1; }
}

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    var h = Holder { s: a };
    let o = Outer { h: h };
    shift(a, o);
    print(a);
}
