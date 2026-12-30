// error: cannot call clear, which may shrink d.rows while s is still used
// w.both holds an array of its own and a reference to d.rows, which clear
// clears through. Its own array is no proof that the shrink is of it alone:
// the reference it holds bounds d.rows too, so a view of exactly d.rows is
// judged against the shrink (#536, §5.1).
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
