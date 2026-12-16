// What a root struct's field may be assigned from (§4.4): its other fields,
// other root structs, and holders that lead only to those.
root struct Source { next: Source&?, n: i64, text: u8[>..], spare: u8[>..] }
struct View { src: u8[>..]&, nums: i64[>..]& }
struct Mixed { s: const u8[:], path: u8[>..]& }

fn doubled(xs: const u8[:]) -> u8[>..] {
    var r: u8[>..] = [];
    for x in xs { r.push(x); r.push(x); }
    return r;
}

fn filled(n: i64) -> u8[>..] {
    var r: u8[>..] = [];
    for i in n { r.push(i as! u8); }
    return r;
}

fn from_other(s: Source&, other: Source&) {
    s.text = doubled(other.text[..]);
    s.spare = doubled(s.text[..]);
    s.text = filled(s.n);
}

// What a linked struct holds besides the link does not lead to s.text.
fn from_linked() {
    var s = Source { null, 1, [9], [] };
    var h = Source { s, 3, [5], [6] };
    s.text = filled(h.n);
    s.spare = doubled(h.text[..]);
    print(s.text.len, " ", s.spare[1]);
}

// keep and redirect take what they store out of one reference of a holder:
// a view is of no array of other elements, and a reference to a whole array
// stays valid over a clear (§5.1).
fn keep(v: View&, m: Mixed&) { m.s = v.src[..]; }
fn redirect(v: View&, m: Mixed&) { m.path .= v.src; }

fn unrelated_stores() {
    var bytes: u8[>..]  = [1];
    var nums:  i64[>..] = [2];
    var other: u8[>..]  = [3];
    let v = View { bytes, nums };
    var m = Mixed { "x", other };
    keep(v, m);
    nums.clear();
    print(m.s[0]);
    var p = Mixed { "y", other };
    redirect(v, p);
    bytes.clear();
    bytes.push(4);
    print(p.s, " ", p.path[0]);
}

fn main() {
    var a = Source { null, 2, [1], [] };
    var b = Source { a, 0, [7, 8], [] };
    from_other(a, b);
    print(a.text.len, " ", a.spare.len, " ", a.spare[4]);
    from_linked();
    unrelated_stores();
}
