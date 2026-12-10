// next_b returns the b of an S that s1 leads to, and a value is built there in
// place while grow_a grows s2.a: another field (§1.3).
struct Rec { name: u8[] }
root struct S { next: S&?, a: Rec[>..], b: Rec[>..] }

fn next_b(x: S&) -> Rec[>..]& {
    let n = x.next;
    if n { return n.b; }
    return x.b;
}

fn grow_a(x: S&) -> Rec {
    x.a.push(Rec { name: "x" });
    return Rec { name: "y" };
}

fn main() {
    var s2 = S { null, [], [] };
    var s1 = S { s2, [], [] };
    next_b(s1).push(grow_a(s2));
    print(s2.a.len, " ", s2.b.len);
}
