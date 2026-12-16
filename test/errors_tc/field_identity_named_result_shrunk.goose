// error: cannot call clear_and_read
// error: while v is still used
// As field_identity_named_result_clear, with the callee clearing r while the
// view of an S's text is still used (§5.1, §7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn step(s: S&) -> S& { let n = s.next; if n { return n; } return s; }
fn clear_and_read(arr: u8[>..]&, v: const u8[:]) { arr.clear(); arr.append([99, 98, 97]); print(v[0]); }
fn make(h: S&) -> u8[>..] {
    var r: u8[>..] = [1, 2, 3];
    var loc = S { step(h), [5] };
    clear_and_read(r, step(loc).text[..]);
    return r;
}
fn main() {
    var s = S { null, [9] };
    var h = S { s, [5] };
    s.text = make(h);
}
