// error: cannot clear r while v is still used
// make returns r by name, so main's s.text = make(h) builds r in place in
// s.text, and v, a view of the text of loc or of an S it links to, may view
// it. A named result is no variable field identity tells apart from a field
// (§5.1, §7.3, §9.2).
root struct S { next: S&?, text: u8[>..] }

fn step(s: S&) -> S& {
    let n = s.next;
    if n { return n; }
    return s;
}

fn make(h: S&) -> u8[>..] {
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
