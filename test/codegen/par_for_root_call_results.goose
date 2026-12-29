// par-test
// A view a function returns out of a holder of the caller's points where that
// holder's record says, in a root struct by the field it was read from
// (§9.5): a par for may read what no iteration writes through it (§11.3), and
// it may outlive the holder.
struct Row { cells: i64[:] }
root struct Table { ids: i64[:], extra: i64[:], head: Row, rows: Row[>..], own: i64[>..] }
struct Pair { left: i64[:], right: i64[:] }

fn ids(t: const Table&) -> const i64[:] { return t.ids; }
fn from(t: const Table&, i: i64) -> const i64[:] { return t.ids[i..]; }
fn passed(t: const Table&) -> const i64[:] { return ids(t); }
fn head(t: const Table&) -> Row { return t.head; }
fn wrapped(t: const Table&) -> Row { return Row { t.extra }; }
fn row(t: const Table&, i: i64) -> const i64[:] { return t.rows[i].cells; }
fn either(t: const Table&, u: const Table&, c: bool) -> const i64[:] {
    return if c { t.ids } else { u.ids };
}
fn replace(t: Table&, x: i64[:]) -> const i64[:] {
    let old = t.ids;
    t.ids = x;
    return old;
}
fn left(p: const Pair&) -> const i64[:] { return p.left; }

fn sum(x: distinct i64[:], o: distinct i64[:]) {
    let t = Table { x, x, Row { x }, [], [] };
    par for i in o.len { o[i] = ids(t)[i] + from(t, i)[0]; }
}

fn main() {
    var a:   i64[>..] = [1, 2, 3, 4];
    var b:   i64[>..] = [10, 20, 30, 40];
    var c:   i64[>..] = [100, 200, 300, 400];
    var out: i64[>..] = [0, 0, 0, 0];
    var t = Table { a[..], b[..], Row { c[..] }, [Row { a[..] }, Row { b[..] }], [5, 6, 7, 8] };
    let u = Table { b[..], b[..], Row { b[..] }, [], [] };
    let p = Pair { a[..], b[..] };
    let o = out[..];
    par for i in 4 { o[i] = ids(t)[i] + from(t, i)[0] + passed(t)[3 - i]; }
    print(out);
    par for i in 4 { o[i] = head(t).cells[i] + wrapped(t).cells[i] + row(t, i % 2)[i]; }
    print(out);
    par for i in 4 { o[i] = either(t, u, i > 1)[i] + left(p)[i]; }
    print(out);
    for round in 2 {
        par for i in 4 { o[i] = ids(t)[i] + round; }
        print(out);
        t.ids = c[..];
    }

    // What the callee stored in the field, beside what the field held before.
    let old = replace(t, b[..]);
    let now = ids(t);
    par for i in 4 { o[i] = old[i] + now[3 - i]; }
    print(out);

    // Another field of the same struct than the one read.
    let own = t.own[..];
    par for i in 4 { own[i] = old[i] * 2; }
    print(t.own);

    sum(a[..], out[..]);
    print(out);

    var kept: const i64[:] = a[..1];
    {
        let inner = Table { b[..], b[..], Row { b[..] }, [], [] };
        kept = ids(inner);
    }
    print(kept);
}
