// par-test
// What a call loads out of a slot of a `const` parameter is as writable as
// the slot's type says, as the same read written directly is (§9.5).
struct N { n: i64 }
struct Row { cells: i64[>..] }
root struct A { s: i64[:], n: N&, list: i64[>..]&, row: Row& }
struct Two { s: i64[:], t: i64[:] }

fn view(a: const A&) -> i64[:] { return a.s; }
fn tail(a: const A&) -> i64[:] { return view(a)[1..]; }
recursive fn down(a: const A&, n: i64) -> i64[:] {
    return if n > 0 { down(a, n - 1) } else { a.s };
}
fn elem(a: const A&, i: i64) -> i64& { return a.s[i]; }
fn node(a: const A&) -> N& { return a.n; }
fn list(a: const A&) -> i64[>..]& { return a.list; }
fn cells(a: const A&) -> i64[:] { return a.row.cells[..]; }
fn first(t: const Two&) -> i64[:] { return t.s; }
fn each<F: fn(i64[:])>(a: const A&) { F(view(a)); }
fn found(a: const A&) -> i64[:] {
    each(a) { x => return x; };
    return a.s;
}

fn copy_view(a: A&, e: const A&) { a.s = view(e); }
fn copy_first(t: Two&, e: const Two&) { t.s = first(e); }
fn poke(a: const A&) {
    view(a)[0] = 10;
    tail(a)[0] += 20;
    down(a, 2)[2] = 30;
    let e .= elem(a, 3);
    e = 40;
    found(a)[4] = 50;
    node(a).n = 60;
    list(a).push(70);
    cells(a)[0] = 80;
}

fn main() {
    var b: i64[>..] = [1, 2, 3, 4, 5];
    var c: i64[>..] = [6, 7, 8, 9, 0];
    var n = N { 1 };
    var l: i64[>..] = [1];
    var row = Row { [1, 2] };
    var a = A { b[..], n, l, row };
    let e = A { c[..], n, l, row };
    poke(e);
    print(c, " ", n, " ", l, " ", row);
    copy_view(a, e);
    a.s[0] = 11;
    print(a.s, " ", b);
    var t = Two { b[..], c[..] };
    let u = Two { c[..], b[..] };
    copy_first(t, u);
    print(t.s);

    // A field beside one holding a `bytes_of` view holds none itself.
    root_text();
}

root struct Text { name: const u8[:], raw: const u8[:] }
fn name(t: const Text&) -> const u8[:] { return t.name; }
fn sums(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}
fn root_text() {
    var nums: i64[>..] = [1, 2, 3];
    let t = Text { "abc", bytes_of(nums) };
    let v = name(t);
    sums(v, nums[..]);
    print(nums);
    nums.clear();
    print(v);
}
