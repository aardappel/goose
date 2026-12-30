// A function value's body and a nested function read a holder of the function
// they are written in while calls that store into it are still running
// (§§7.5, 9.5). What those calls put there decides what the reads allow:
// slices of anything the reader neither writes, shrinks nor outlives are
// fine, and so is a store the read comes before.
struct A { s: i64[:] }
root struct R { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }
fn before<F: fn(i64)>(a: A&, x: i64[:]) { F(1); a.s = x; }
fn looped<F: fn(i64)>(a: A&, x: i64[:]) { for i in 2 { F(i); a.s = x; } }
fn eachref<F: fn(i64)>(p: i64[:]&, x: i64[:]) { p = x; F(1); }
fn eachvalue<F: fn(i64)>(a: A&, c: A) { a = c; F(1); }
fn copy(p: R&, q: R&) { q.s = p.s; }

recursive fn rec<F: fn(i64)>(n: i64, a: A&, x: i64[:]) {
    F(n);
    a.s = x;
    if n > 0 { rec(n - 1, a, x, F); }
}

fn find(a: A&, x: i64[:]) -> i64[:] {
    each(a, x) { return a.s; };
    return a.s;
}

// Each call hands the block a holder that views `b` or `c`, never `out`.
fn marked(b: i64[>..]&, c: i64[>..]&) {
    var out: i64[>..] = [1, 2, 3, 4];
    var a = A { b[..] };
    var a2 = A { b[..] };
    let o = out[..];
    each(a, c[..]) { par for i in 4 { o[i] = a.s[3 - i]; } };
    print(out);
    looped(a, b[..]) { par for i in 4 { o[i] += a.s[3 - i]; } };
    print(out);
    rec(3, a, b[..]) { par for i in 4 { o[i] = a.s[i]; } };
    print(out);
    // The slice of `out` goes into another holder.
    each(a2, out[..]) { par for i in 4 { o[i] = a.s[3 - i]; } };
    print(out);
    var w = b[..];
    eachref(w, c[..]) { par for i in 4 { o[i] = w[i] * 2; } };
    print(out);
    eachvalue(a, A { c[..] }) { par for i in 4 { o[i] = a.s[i] + 1; } };
    print(out);
    fn step(p: A&, x: i64[:]) {
        p.s = x;
        par for i in 4 { o[i] = a.s[3 - i]; }
    }
    step(a2, b[..]);
    step(a, b[..]);
    print(out);
    // The store of the slice of `out` comes after the block.
    before(a, out[..]) { par for i in 4 { o[i] = a.s[i] * 3; } };
    print(out);
}

// One nested function under calls that leave `a` with different slices.
fn reused(b: i64[>..]&, c: i64[>..]&) {
    var a = A { b[..] };
    fn look(i: i64) { print(a.s[0]); }
    each(a, b[..], look);
    each(a, c[..], look);
    each(a, b[..], look);
}

// A holder copied onto itself gains nothing.
fn onto_itself(b: i64[>..]&) -> i64 {
    var kept = b[..];
    {
        var r = R { b[..] };
        fn same(p: R&) { copy(r, p); kept = r.s; }
        same(r);
    }
    return kept[1];
}

fn main() {
    var b: i64[>..] = [3, 4, 5, 6];
    var c: i64[>..] = [9, 8, 7, 6];
    marked(b, c);
    reused(b, c);
    print(onto_itself(b));
    var a = A { b[..] };
    print(find(a, c[..])[0]);
    // What a call left behind goes once the holder is assigned anew.
    each(a, c[..]) { print(a.s[1]); };
    a.s = b[..];
    print(a.s);
}
