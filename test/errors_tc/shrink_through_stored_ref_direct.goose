// xfail: accepts-invalid
// error: cannot call clear, which shrinks w.both while s is still used
// As shrink_through_stored_ref, with s an exact view of d.rows. ShrinkTargets
// takes the shrink through w.both.target to be of w's own storage, which holds
// an array, so a view of the array the reference leads to is not caught
// (§5.1).
root struct Dest { next: Dest&?, rows: u8[>..] }
struct Both { target: u8[>..]&, own: u8[>..] }
root struct Writer { both: Both }

fn clear(w: Writer&, own: u8[>..]&) {
    w.both.target.clear();
}

fn main() {
    var d = Dest { null, [1] };
    var w = Writer { Both { d.rows, [2] } };
    let s = d.rows[..];
    clear(w, w.both.own);
    print(s.len);
}
