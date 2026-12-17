// error: cannot clear r while v is still used
// As field_identity_named_result_clear, with another shrink judged by field
// identity before r's declaration is checked: r is a named result all the
// same, which main builds in place in s.text (§5.1, §7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }

fn step(s: S&) -> S& {
    let n = s.next;
    if n { return n; }
    return s;
}

fn make(h: S&) -> u8[>..] {
    var loc0 = S { step(h), [5] };
    let v0 = step(loc0).text[..];
    var scratch: u8[>..] = [4];
    scratch.clear();
    print(v0[0]);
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
