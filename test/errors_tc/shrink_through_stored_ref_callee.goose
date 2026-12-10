// error: cannot call clear_use: it shrinks w.both while s is still used
// As shrink_through_stored_ref, with the view passed to the callee that clears
// (§5.1).
root struct Dest { next: Dest&?, rows: u8[>..] }
struct Both { target: u8[>..]&, own: u8[>..] }
root struct Writer { both: Both }

fn step(d: Dest&) -> Dest& {
    let n = d.next;
    if n { return n; }
    return d;
}

fn clear_use(w: Writer&, own: u8[>..]&, s: const u8[:]) -> i64 {
    w.both.target.clear();
    return s.len;
}

fn main() {
    var d = Dest { null, [1] };
    var w = Writer { Both { d.rows, [2] } };
    print(clear_use(w, w.both.own, step(d).rows[..]));
}
