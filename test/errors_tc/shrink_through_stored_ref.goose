// error: cannot call clear
// error: while s is still used
// w.both holds both an array of its own and a reference to d.rows, which clear
// clears through. clear is also passed w.both.own, an array in w's own storage,
// but a root whose storage holds references is no proof that a shrink there is
// of its own storage (§5.1).
root struct Dest { next: Dest&?, rows: u8[>..] }
struct Both { target: u8[>..]&, own: u8[>..] }
root struct Writer { both: Both }

fn step(d: Dest&) -> Dest& {
    let n = d.next;
    if n { return n; }
    return d;
}

fn clear(w: Writer&, own: u8[>..]&) {
    w.both.target.clear();
}

fn main() {
    var d = Dest { null, [1] };
    var w = Writer { Both { d.rows, [2] } };
    let s = step(d).rows[..];
    clear(w, w.both.own);
    print(s.len);
}
