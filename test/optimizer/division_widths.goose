// A division by what is shown not to be 0 has no check, and the smallest value
// of a type narrower than i64 divided by -1 wraps to itself (§6.2) without one.
// i64's own is an abort, so it is excluded where it can occur.
let low32: i32[3] = [-2147483647 - 1, -1, 7];
let low16: i16[3] = [-32768, -1, 7];
let low8:  i8[3]  = [-128, -1, 7];
let low64: i64[3] = [-9223372036854775807 - 1, -1, 7];
let high:  u64[3] = [0xffffffffffffffff, 9223372036854775808, 7];

abortfree fn by32(a: i32, b: i32) -> i32, i32 { if b != 0 { return a / b, a % b; } return 0, 0; }
abortfree fn by16(a: i16, b: i16) -> i16, i16 { if b != 0 { return a / b, a % b; } return 0, 0; }
abortfree fn by8(a: i8, b: i8) -> i8, i8 { if b != 0 { return a / b, a % b; } return 0, 0; }
abortfree fn by64(a: i64, b: i64) -> i64, i64 {
    if b == 0 { return 0, 0; }
    if b == -1 { return 0, a % b; }
    return a / b, a % b;
}
abortfree fn unsigned(a: u64, b: u64) -> u64, u64 { if b != 0 { return a / b, a % b; } return 0, 0; }
abortfree fn assigned(a: i32, b: i32) -> i32 {
    var x = a;
    if b != 0 { x /= b; }
    if b != 0 { x %= b; }
    x
}
abortfree fn lanes(to: distinct i32[:], xs: const i32[:], by: const i32[:]) {
    if xs.len != by.len || xs.len != to.len { return; }
    simd for i in xs.len {
        let d = by[i];
        to[i] = if d != 0 { xs[i] / d } else { 5 };
    }
}
// A guard that gives the divisor another value, on every path where it was 0.
abortfree fn replaced(a: i32, by: i32, c: u64, d: u64) -> i64, u64 {
    var b = by;
    if b == 0 { b = 1; }
    let e = if by != 0 { by } else { 3 };
    var f = d;
    if f == 0 { f = 0xffffffffffffffff; }
    return (a / b) as i64 + a % e, c / f;
}
abortfree fn neither(a: i64, by: i64) -> i64 {
    var b = by;
    if b == 0 || b == -1 { b = 2; }
    a / b
}
abortfree fn gcd(a: u64, b: u64) -> u64 {
    var x = a;
    var y = b;
    while y != 0 {
        let r = x % y;
        x = y;
        y = r;
    }
    x
}
abortfree fn whole(a: u64, b: u64) -> u64 requires b != 0 { a / b }
abortfree fn called(a: u64, b: u64) -> u64 { if a > b { whole(b, a) + whole(b, 0xffffffffffffffff) } else { 0 } }
// Tests of the divisor that a write undoes, or that let 0 through.
fn undone(a: u64, by: u64, way: i64) -> u64 {
    var b = by;
    if b != 0 && way == 0 { b >>= 1; return a / b; }
    if b != 0 && way == 1 {
        for i in 2 {
            if i == 1 { return a / b; }
            b -= 1;
        }
    }
    if b <= a && way == 2 { return a / b; }
    if b == 0 { b = a; }
    a / b
}
// What the divisor's own evaluation makes of the dividend is no fact about it.
fn changed(a: i64) -> i64 {
    var x = a;
    x / (block { x = 5; -1 })
}

fn main() {
    for k in 3 {
        let q, r = by32(low32[0], low32[k]);
        let q2, r2 = by16(low16[0], low16[k]);
        let q3, r3 = by8(low8[0], low8[k]);
        let q4, r4 = by64(low64[0], low64[k]);
        let q5, r5 = unsigned(high[0], high[k]);
        print(q, " ", r, " ", q2, " ", r2, " ", q3, " ", r3, " ", q4, " ", r4, " ", q5, " ", r5);
        print(assigned(low32[0], low32[k]), " ", neither(low64[0], low64[k]), " ", gcd(high[k], high[2] * 6));
        let i, u = replaced(low32[k], low32[1] + k as! i32, high[k], high[2] * k as! u64);
        print(i, " ", u, " ", called(high[k], high[1]));
    }
    var to: i32[>..] = [];
    var xs: i32[>..] = [];
    var by: i32[>..] = [];
    for i in 40 {
        to.push(0);
        xs.push(low32[i % 3]);
        by.push(if i % 5 == 0 { 0 } else { low32[1] });
    }
    lanes(to[..], xs[..], by[..]);
    print(to);
    print(changed(low64[2]));
    for way in 4 { print(undone(high[0], high[2], way)); }
    print(undone(high[0], high[2] / 7, 0));
}
