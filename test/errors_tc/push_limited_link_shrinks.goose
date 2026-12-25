// xfail: accepts-invalid
// error: cannot pop s.l
// An element that holds a relative reference is built in the array, also in a
// limited one, so what it runs first may not shrink the array (§4.2).
struct N { v: i64 }
struct L { n: N&<u32> }
struct S { n: N, l: L[..4] }
fn main() {
    var s = S { N { 5 }, [] };
    s.l.push(L { s.n });
    s.l.push({ s.l.pop(); L { s.n } });
    print(s.l.len);
}
