// error: cannot clear r while v is still used
// As field_identity_named_result_clear, with make's result type inferred: r is
// still built in place in s.text, whatever the body has returned so far
// (§5.1, §7.1, §7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }
fn step(s: S&) -> S& { let n = s.next; if n { return n; } return s; }
fn make(h: S&) {
    var r: u8[>..] = [1, 2, 3];
    var loc = S { step(h), [5] };
    let v = step(loc).text[..];
    r.clear();
    r.append([99, 98, 97]);
    print(v[0]);
    return r;
}
fn main() {
    var s = S { null, [9] };
    var h = S { s, [5] };
    s.text = make(h);
}
