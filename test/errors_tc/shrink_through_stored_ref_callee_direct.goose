// error: cannot call clear_use: it may shrink d.rows while s is still used
// As shrink_through_stored_ref_direct, with the view passed to the callee that
// clears (#536, §5.1).
root struct Dest { next: Dest&?, rows: u8[>..] }
struct Both { target: u8[>..]&, own: u8[>..] }
root struct Writer { both: Both }

fn clear_use(w: Writer&, own: u8[>..]&, s: const u8[:]) -> i64 {
    w.both.target.clear();
    return s.len;
}

fn main() {
    var d = Dest { null, [1] };
    var w = Writer { Both { d.rows, [2] } };
    print(clear_use(w, w.both.own, d.rows[..]));
}
