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

    let first = &a[0];
    let scalar = 17;
    let r = &scalar;
    var views: const i64[:][4] = [a[..]; 4];
    par for i in 4 {
        assert(first .== a[0] && r .== scalar);
        views[i] = a[i..];
    }
    a[2] = 42;
    assert(views[2][0] == 42);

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
