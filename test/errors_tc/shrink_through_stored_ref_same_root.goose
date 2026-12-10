// error: cannot call clear, which shrinks w.both while s is still used: it may hold a reference or slice into it
// As shrink_through_stored_ref, with the view in another field of the root type
// that holds the reference (§5.1).
struct Both { target: u8[>..]&, own: u8[>..] }
root struct W { next: W&?, both: Both, rows: u8[>..] }

fn step(w: W&) -> W& {
    let n = w.next;
    if n { return n; }
    return w;
}

fn clear(w: W&, own: u8[>..]&) {
    w.both.target.clear();
}

fn main() {
    var spare: u8[>..] = [9];
    var d = W { null, Both { spare, [8] }, [1] };
    var w = W { null, Both { d.rows, [2] }, [3] };
    let s = step(d).rows[..];
    clear(w, w.both.own);
    print(s.len);
}
