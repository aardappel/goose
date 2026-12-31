// Images (§12) of types that hold themselves directly: a variant that does
// stores the size of its payload, which from_bytes checks against what is
// there, and a reference to such a variant is to what comes after that size.
import std;

enum E {
    Zero,
    One { v: i16 },
    Two { l: E.., m: u8, r: E.. },
    Many { xs: E..[u8] },
    Text { s: u8[varint], e: E.. },
    Pair { p: P },
}
struct P { a: E.., b: u8[], c: E.. }
enum Link { None, At { up: Link.At&<u32>?, l: Link.., v: i64 }, To { at: Link.At&<u32>? } }

recursive fn make(d: i64, s: i64) -> E.. {
    if d <= 0 { if s % 2 == 0 { return E.Zero; } return E.One { v: s as! i16 }; }
    if s % 4 == 0 { return E.Two { l: make(d - 1, s + 1), m: 9, r: make(d - 2, s + 3) }; }
    if s % 4 == 1 { return E.Many { xs: [make(d - 1, s + 2), E.Zero, make(d - 1, s + 3)] }; }
    if s % 4 == 2 { return E.Text { s: "hey", e: make(d - 1, s + 2) }; }
    return E.Pair { p: P { a: make(d - 1, s + 1), b: "bb", c: make(d - 2, s + 2) } };
}
recursive fn same(e: E..&) -> E.. {
    match e {
        Zero => { return E.Zero; },
        One o => { return E.One { v: o.v }; },
        Two &t => { return E.Two { l: same(t.l), m: t.m, r: same(t.r) }; },
        Many &m => { return E.Many { xs: build<E..>() { o => for x in m.xs { o.push(same(x)); } } }; },
        Text &t => { return E.Text { s: copy(t.s), e: same(t.e) }; },
        Pair &p => { return E.Pair { p: P { a: same(p.p.a), b: copy(p.p.b), c: same(p.p.c) } }; },
    }
}
recursive fn deep(d: i64) -> E.. {
    if d == 0 { return E.Zero; }
    return E.Two { l: E.Zero, m: 1, r: deep(d - 1) };
}
fn links(xs: Link..[:]) {
    for x in xs {
        match x {
            At &a => { let up .= a.up; if up { print(a.v, " up ", up.v); } },
            To &t => { let at .= t.at; if at { print("to ", at.v); } },
            _ => {},
        }
    }
}

fn main() {
    var es: E..[>..] = [];
    for i in 5 { es.push(make(i, i)); }
    let image = es.to_bytes();
    let back, ok = from_bytes<E..[>..]>(image);
    print(image.len, " ", ok, " ", back == es);

    // Whatever byte is damaged, an image that is taken is the image of what
    // is read from it.
    var taken = 0;
    var bad: u8[>..] = image[..];
    for i in image.len {
        for flip in [1, 3, 0x80, 0xff] {
            bad[i] ^= flip as! u8;
            let b, fine = from_bytes<E..[>..]>(bad);
            if fine {
                taken++;
                var again: E..[>..] = [];
                for e in b { again.push(same(e)); }
                if !(again.to_bytes() == bad[..]) { print("differs: ", i, " ", flip); }
            }
            bad[i] ^= flip as! u8;
        }
        let b, fine = from_bytes<E..[>..]>(image[..i]);
        if fine && !(b.to_bytes() == image[..i]) { print("short image taken: ", i); }
    }
    print(taken > 0, " ", taken < image.len * 4);

    for d in [900, 1200] {
        var s: E..[>..] = [];
        s.push(deep(d));
        let copied: E..[>..] = s[..];
        let sb, sok = from_bytes<E..[>..]>(s.to_bytes());
        print(d, " ", sok, " ", copied == s);
    }

    var ls: Link..[>..] = [];
    ls.push(Link.To { at: null });
    ls.push(Link.At { up: null, l: Link.None, v: 1 });
    ls.push(Link.At { up: null, l: Link.At { up: null, l: Link.None, v: 3 }, v: 2 });
    for x in ls {
        match x {
            At &a => {
                for y in ls {
                    match y {
                        At &b => { if b.v != a.v { a.up .= b; } },
                        To &t => { t.at .= a; },
                        _ => {},
                    }
                }
            },
            _ => {},
        }
    }
    links(ls[..]);
    let lb, lok = from_bytes<Link..[>..]>(ls.to_bytes());
    print(lok);
    links(lb[..]);
}
