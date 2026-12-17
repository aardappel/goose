// par-test
// Arrays of the enclosing function captured by a par for and written at
// the iteration's index (§11.3): a fixed-size local, which the body must
// reach in place rather than as a copy, also where the function is inlined
// into its caller; a growable local and a growable global, which arrive as
// a pointer and their stack; and a fixed array inside a local struct.

var counts: i64[>..] = [];

struct Pair { lo: i64[4], hi: i64[4] }

fn squares() -> i64[4] {
    var a: i64[4] = [0, 0, 0, 0];
    par for k in 4 { a[k] = k * k; }
    return a;
}

fn main() {
    var a: i64[4] = [0, 0, 0, 0];
    par for k in 4 { a[k] = k + 1; }
    print(a);
    print(squares());

    var g: i64[>..] = [0, 0, 0, 0, 0, 0];
    par for k in g.len { g[k] = 10 * k; }
    print(g);
    var h: i64[>..] = [];
    h.resize(g.len, 0);
    par for k in g.len { h[k] = g[k] + 1; }
    print(h);

    counts.resize(5, 0);
    par for k in 5 { counts[k] = k * 3; }
    print(counts);

    var p = Pair { lo: [0, 0, 0, 0], hi: [0, 0, 0, 0] };
    par for k in 4 {
        p.lo[k] = k;
        p.hi[k] = 10 - k;
    }
    print(p.lo, " ", p.hi);
}
