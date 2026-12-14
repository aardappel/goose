// error: cannot call clear, which may shrink d.rows while s is still used
// As shrink_through_stored_ref_direct, with the view in another field of the
// root type that holds the reference (#536, §5.1).
struct Both { target: u8[>..]&, own: u8[>..] }
root struct W { both: Both, rows: u8[>..] }

fn clear(w: W&, own: u8[>..]&) {
    w.both.target.clear();
}

fn main() {
    var spare: u8[>..] = [9];
    var d = W { Both { spare, [8] }, [1] };
    var w = W { Both { d.rows, [2] }, [3] };
    let s = d.rows[..];
    clear(w, w.both.own);
    print(s.len);
}
