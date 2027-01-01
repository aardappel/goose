// Images of recursive types (§12): each nested array carries the bytes its
// elements take, which from_bytes checks against the elements, and nesting
// past the depth it follows is refused. Elements are compared, copied and
// skipped by those sizes.
import std;

enum J { Null, Num { v: f64 }, Str { s: u8[varint] }, Arr { k: J..[] }, Obj { m: M[varint] } }
struct M { key: u8[varint], val: J.. }
struct Wide { v: i32, kids: Wide[u64] }
struct Small { kids: Small[u8] }

recursive fn some(d: i64) -> J.. {
    if d == 0 { return J.Null; }
    if d == 1 { return J.Str { s: "leaf" }; }
    if d % 2 == 0 { return J.Arr { k: [some(d - 1), J.Num { v: 1.5 }, some(d - 2)] }; }
    return J.Obj { m: [M { key: "a", val: some(d - 1) }, M { key: "bc", val: some(0) }] };
}
recursive fn walk(j: J..&) -> i64 {
    match j {
        Null => { return 1; },
        Num => { return 2; },
        Str &s => { return s.s.len; },
        Arr &a => { var n = 0; for x in a.k { n += walk(x); } return n; },
        Obj &o => { var n = 0; for x in o.m { n += x.key.len + walk(x.val); } return n; },
    }
}
recursive fn wide(d: i32) -> Wide { return Wide { v: d, kids: if d > 0 { [wide(d - 1), wide(0)] } else { [] } }; }
recursive fn deep(d: i64) -> Small { return Small { kids: if d > 0 { [deep(d - 1)] } else { [] } }; }

fn main() {
    var js: J..[>..] = [];
    for i in 7 { js.push(some(i)); }
    var total = 0;
    for j in js { total += walk(j); }
    print(js.len, " ", total);
    let image = js.to_bytes();
    let back, ok = from_bytes<J..[>..]>(image);
    print(image.len, " ", ok, " ", back == js);

    // Whatever byte is damaged, an image that is taken holds a whole value.
    var taken = 0;
    for i in image.len {
        for flip in [1, 0x80, 0xff] {
            var bad: u8[>..] = image[..];
            bad[i] ^= flip as! u8;
            let b, fine = from_bytes<J..[>..]>(bad);
            if fine {
                taken++;
                for j in b { total += walk(j) & 0; }
            }
        }
        let b, fine = from_bytes<J..[>..]>(image[..i]);
        if fine { print("short image taken: ", i); }
    }
    print(taken > 0, " ", taken < image.len * 3);

    var ws: Wide[>..] = [];
    ws.push(wide(3));
    let wb, wok = from_bytes<Wide[>..]>(ws.to_bytes());
    print(wok, " ", wb);

    for d in [900, 1200] {
        var s: Small[>..] = [];
        s.push(deep(d));
        let copied: Small[>..] = s[..];
        let sb, sok = from_bytes<Small[>..]>(s.to_bytes());
        print(d, " ", sok, " ", copied == s);
    }
}
