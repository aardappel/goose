// Each field of a root struct is a storage of its own: a `bytes_of` view in one
// is no view the others hold, and views the array it was made of only
// (§§5.1, 11.3, 12).
struct Text { t: const u8[:] }
root struct A { name: const u8[:], raw: const u8[:] }
root struct Beside { text: Text, raw: const u8[:] }
root struct Link { a: const A&, name: const u8[:] }
root struct Owner { raw: const u8[:], list: i64[>..] }
root struct Typed { raw: const i64[:], n: i64 }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s);
}

// The other field, passed on beside the array viewed.
fn name(a: const A&, b: i64[>..]&) {
    print(a.raw[0]);
    clear(a.name, b);
}
recursive fn deeper(a: const A&, b: i64[>..]&, n: i64) {
    if n > 0 { deeper(a, b, n - 1); } else { clear(a.name, b); }
}
fn linked(x: const Link&, b: i64[>..]&) {
    print(x.a.raw[0]);
    clear(x.name, b);
}
fn sums(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}
fn sums_of(a: const A&, o: i64[:]) { sums(a.name, o); }

// A view stored in one field, and one copied out of the other.
fn store(a: A&, c: const A&, b: i64[>..]&) {
    a.raw = bytes_of(b);
    clear(c.name, b);
}
fn copy_name(d: A&, a: const A&) { d.name = a.name; }

// The view itself, beside another array.
fn first(s: const u8[:], b: i64[>..]&) -> i64 {
    b.clear();
    b.push(9);
    return s[0];
}
fn raw(a: const A&, b: i64[>..]&) -> i64 { return first(a.raw, b); }
recursive fn raw_deeper(a: const A&, b: i64[>..]&, n: i64) -> i64 {
    if n > 0 { return raw_deeper(a, b, n - 1); }
    let v = a.raw;
    b.clear();
    b.push(9);
    return v[0];
}
fn unpack(a: const A&, out: i64[>..]&) {
    let v = a.raw;
    out.clear();
    for x in v { out.push(x); }
}
fn relist(o: Owner&) {
    o.list.clear();
    o.list.push(1);
    print(o.raw[0]);
}
fn typed(a: const Typed&, b: i64[>..]&) {
    let v = a.raw;
    b.clear();
    b.push(9);
    print(v[0]);
}

fn others() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { "abc", bytes_of(b) };
    name(a, b);
}
fn recursed() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { "abc", bytes_of(b) };
    deeper(a, b, 2);
}
fn links() {
    var b: i64[>..] = [5, 6];
    let a = A { "abc", bytes_of(b) };
    let x = Link { a, "def" };
    linked(x, b);
}
fn referred() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { "abc", bytes_of(b) };
    let r: const A& = a;
    let v = r.name;
    b.clear();
    b.push(9);
    print(v);
}
fn stored() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { "abc", "x" };
    let c = A { "ghi", "x" };
    store(a, c, b);
}
fn copied() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { "abc", bytes_of(b) };
    var d = A { "x", "y" };
    copy_name(d, a);
    let h = Beside { Text { "jkl" }, bytes_of(b) };
    let c = h.text;
    b.clear();
    b.push(9);
    print(d.name, " ", d.raw, " ", c.t);
}
fn summed() {
    var b: i64[>..] = [1, 2, 3];
    let a = A { "abc", bytes_of(b) };
    sums_of(a, b[..]);
    print(b);
}
fn elsewhere() {
    var b: i64[>..] = [1, 2];
    var c: i64[>..] = [5];
    let a = A { "abc", bytes_of(b) };
    print(raw(a, c), " ", raw_deeper(a, c, 1), " ", a.raw[8]);
    unpack(a, c);
    print(c);
    var o = Owner { bytes_of(b), [] };
    relist(o);
    let t = Typed { b[..], 1 };
    typed(t, c);
}

fn main() {
    others();
    recursed();
    links();
    referred();
    stored();
    copied();
    summed();
    elsewhere();
}
