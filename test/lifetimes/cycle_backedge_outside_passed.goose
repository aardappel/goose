// What a recursive function stores or binds outside its cycle, and what a
// block returns out of it, is mapped through the entry call's arguments,
// which holds where every call back into the cycle passes the parameter on
// at the same storage (§7.8): box and q hold views of z alone, so d1.text
// may be cleared while they are used, and the halves of t a block returns
// out of first_odd are views of t.
root struct D { next: D&?, text: u8[>..] }
struct Box { r: const u8[:] }

recursive fn halves<F: fn(const u8[:])>(s: const u8[:]) {
    F(s);
    if s.len > 1 {
        halves(s[..s.len / 2], F);
        halves(s[s.len / 2..], F);
    }
}

fn first_odd(s: const u8[:]) -> const u8[:] {
    halves(s) { x =>
        if x.len == 1 && x[0] % 2 == 1 {
            return x;
        }
    };
    return s[..0];
}

fn main() {
    var d2 = D { null, [2] };
    var d1 = D { d2, [1] };
    var z: u8[1] = [3];
    var box = Box { r: z[..] };
    var q: const u8[:] = z[..];
    recursive fn keep(d: D&, s: const u8[:], n: i64) {
        if n > 0 {
            keep(d, s, n - 1);
            return;
        }
        box.r = s;
        q = s;
    }
    keep(d1, z[..], 2);
    let r = box.r;
    let p = q;
    d1.text.clear();
    d1.text.push(99);
    print(r[0], " ", p[0]);
    var t: u8[>..] = [2, 4, 5, 6];
    let o = first_odd(t[..]);
    d1.text.clear();
    print(o[0]);
}
