// error: cannot clear out while v is still used
// `return` in the block leaves `find` with what `each` stored, a slice of
// the argument (§§5.1, 7.5, 9.5).
struct A { s: i64[:] }

fn each<F: fn(i64)>(a: A&, x: i64[:]) { a.s = x; F(1); }

fn find(a: A&, x: i64[:]) -> i64[:] {
    each(a, x) { return a.s; };
    return a.s;
}

fn main() {
    var b:   i64[>..] = [3, 4, 5, 6];
    var out: i64[>..] = [1, 2, 3, 4];
    var a = A { b[..] };
    let v = find(a, out[..]);
    out.clear();
    out.push(77);
    print(v[0]);
}
