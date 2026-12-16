// As shrink_through_stored_ref, with clear shrinking w.both's own array
// instead of what w.both.target refers to: a field of Writer, never d.rows
// (§5.1, §9.2).
root struct Dest { next: Dest&?, rows: u8[>..] }
struct Both { target: u8[>..]&, own: u8[>..] }
root struct Writer { both: Both }

fn step(d: Dest&) -> Dest& {
    let n = d.next;
    if n { return n; }
    return d;
}

fn clear(w: Writer&) {
    w.both.own.clear();
}

fn main() {
    var d = Dest { null, [1] };
    var w = Writer { Both { d.rows, [2] } };
    let s = step(d).rows[..];
    clear(w);
    print(s.len);
}
