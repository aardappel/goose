// error: cannot assign through this path
// A view of a `const` parameter's own array is read-only as a call's result
// too, where a view out of one of its slots is not (§9.5).
root struct A { own: i64[>..], view: i64[:] }

fn pick(a: const A&, own: bool) -> i64[:] { return if own { a.own[..] } else { a.view }; }
fn poke(a: const A&) { pick(a, true)[0] = 9; }

fn main() {
    var c: i64[>..] = [3, 4];
    let a = A { [1, 2], c[..] };
    poke(a);
    print(a.own);
}
