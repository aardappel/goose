// error: cannot call clear_and_read
// error: while v is still used
// As field_identity_named_result_clear, with r the view still used and the
// clear of an S's text in a callee (§5.1, §7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }
struct Box { s: S& }
fn step(s: S&) -> S& { let n = s.next; if n { return n; } return s; }

fn clear_and_read(arr: u8[>..]&, v: const u8[:]) {
    arr.clear();
    arr.append([99, 98, 97]);
    print(v[0]);
}

fn make(b: Box&) -> u8[>..] {
    var r: u8[>..] = [1, 2, 3];
    var loc = S { step(b.s), [5] };
    clear_and_read(step(loc).text, r[..]);
    return r;
}

fn main() {
    var s = S { null, [9] };
    var box = Box { s };
    s.text = make(box);
}
