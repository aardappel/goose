// error: abortfree fn add may abort: nothing shows b.len + 1 <= 16
// error: abortfree fn join may abort: nothing shows b.len + s.len <= its capacity
// error: abortfree fn keep may abort: nothing shows that the limited array has the capacity
// error: abortfree fn last may abort: nothing shows b.len > 0
// error: abortfree fn drop may abort: nothing shows n <= b.len
// error: abortfree fn grow may abort: nothing shows n <= 16
// error: abortfree fn cut may abort: nothing shows n >= 0
// error: abortfree fn swap may abort: nothing shows that a[..] and b[..] are of the same length
// What an array can refuse (§7.19).
abortfree fn add(b: u8[..16]&, x: u8) { b.push(x); }
abortfree fn join(b: u8[..]&, s: const u8[:]) { b.append(s); }
abortfree fn keep(s: const u8[:]) -> u8[..16] { return s; }
abortfree fn last(b: u8[>..<]&) -> u8 { b.pop() }
abortfree fn drop(b: u8[>..<]&, n: i64) { if n >= 0 { b.pop_n(n); } }
abortfree fn grow(b: u8[..16]&, n: i64) { if n >= 0 { b.resize(n, 0); } }
abortfree fn cut(b: u8[>..<]&, n: i64) { if n <= b.len { b.resize(n); } }
abortfree fn swap(a: i64[>..]&, b: i64[>..]&) { a[..].move_from(b[..]); }
fn main() {
    let n = hardware_threads();
    var b: u8[..16] = [];
    var c: u8[..] = [..n];
    var d: u8[>..<] = [1, 2, 3];
    grow(b, n);
    add(b, 1);
    join(c, "abc");
    drop(d, n);
    cut(d, n);
    print(keep("abc"), last(d));
    var e: i64[>..] = [1];
    var f: i64[>..] = [2, 3];
    swap(e, f);
}
