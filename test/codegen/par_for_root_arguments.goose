// par-test
// A marked loop's body hands a root struct to a function that reads through
// its fields (§11.3): the arrays those hold are read by every iteration, and
// another array is written.
struct Span { s: const i64[:] }
root struct Tables { a: const i64[:], inner: Span, n: i64 = 0 }
struct Holder { t: const Tables& }

fn both(t: Tables&, i: i64) -> i64 { return t.a[i] * 10 + t.inner.s[3 - i] + t.n; }
fn held(h: Holder&, i: i64) -> i64 { return both(h.t, i); }

fn main() {
    var xs:  i64[>..] = [1, 2, 3, 4];
    var ys:  i64[>..] = [5, 6, 7, 8];
    var out: i64[>..] = [0, 0, 0, 0];
    var t = Tables { ys[..], Span { ys[..] } };
    t.a = xs[..];
    par for i in 4 { out[i] = both(t, i); }
    print(out);
    t.n = 100;
    let h = Holder { t };
    par for i in 4 { out[i] = held(h, i); }
    print(out);
    // Its own array once the loop no longer reads it.
    par for &y, i in ys { y = i; }
    print(both(t, 0));
}
