// A `var` array or struct of numbers filled by element before it is assigned:
// what every path has written may be read, and once that is all of it, it is
// assigned (§4.4).
struct V3 { x: f64, y: f64, z: f64 }
struct P { pos: f64[3], id: i64 }
const N = 4;

fn whole() -> f64[8] { var a: f64[8]; for l in 8 { a[l] = 1.0; } return a; }
fn field() -> V3 { var v: V3; v.x = 1.0; v.y = v.x + 1.0; v.z = v.y * 2.0; return v; }
fn mat(a: f64[3][3], b: f64[3][3]) -> f64[3][3] {
    var m: f64[3][3];
    for i in 3 { for j in 3 { m[i][j] = 0.0; for k in 3 { m[i][j] += a[i][k] * b[k][j]; } } }
    return m;
}
fn colmajor() -> i64[2][3] { var m: i64[2][3]; for j in 2 { for i in 3 { m[i][j] = i * 10 + j; } } return m; }
fn flat() -> i64[16] { var m: i64[16]; for r in 4 { for c in 4 { m[r * 4 + c] = r - c; } } return m; }
fn pairs() -> i64[8] { var m: i64[8]; for r in 4 { m[2 * r + 1] = 1; m[r * 2] = r; } return m; }
fn back() -> i64[N] { var m: i64[N]; for r in N { m[N - 1 - r] = r; } return m; }
// Reads of what earlier iterations wrote, over what was written before.
fn sched() -> u32 {
    var w: u32[64];
    for i in 16 { w[i] = (i as u32) * 7; }
    for i in 16..64 { w[i] = w[i - 16] + w[i - 7] + (w[i - 2] >> 3); }
    var s: u32 = 0;
    for x in w { s = s + x; }
    return s;
}
fn fib() -> i64 { var f: i64[20]; f[0] = 0; f[1] = 1; for i in 2..20 { f[i] = f[i - 1] + f[i - 2]; } return f[19]; }
fn prefix(xs: i64[5]) -> i64[6] { var p: i64[6]; p[0] = 0; for x, i in xs { p[i + 1] = p[i] + x; } return p; }
fn dp() -> i64 {
    var t: i64[5][5];
    for j in 5 { t[0][j] = 1; }
    for i in 1..5 { t[i][0] = 1; for j in 1..5 { t[i][j] = t[i - 1][j] + t[i][j - 1] + t[i - 1][j - 1]; } }
    return t[4][4];
}
fn gen<T, i64 K>(xs: T[K]) -> T[K] { var a: T[K]; for i in K { a[i] = xs[K - 1 - i]; } return a; }
fn lens() -> i64 { var a: i64[7]; for i in a.len { a[i] = i; } var s = 0; for x in a { s += x; } return s; }
fn branches(c: bool) -> i64 {
    var a: i64[2];
    if c { a[0] = 1; a[1] = 2; } else { a = [5, 6]; }
    var b: i64[2];
    if c { b[1] = 1; b[0] = 9; } else { b[0] = 3; }
    return a[0] + a[1] + b[0];
}
fn cont() -> i64 { var a: i64[6]; for i in 6 { if i % 2 == 0 { a[i] = 1; continue; } a[i] = 2; } var s = 0; for x in a { s = s * 10 + x; } return s; }
fn parts() -> f64 { var p: P[2]; for i in 2 { p[i].id = i; for k in 3 { p[i].pos[k] = 0.5; } } return p[1].pos[2] + p[0].id; }
fn unrolled() -> i64 { var a: i64[3]; for k in 3 { a[k] = k * k; } return a[2] + a.len; }
fn upto() -> i64 { var a: u8[256]; for i: u8 in 0..256 { a[i] = i; } var s = 0; for x in a { s += x; } return s; }
fn some() -> i64 { var a: i64[8]; for i in 4 { a[i] = i; } var s = 0; for i in 4 { s += a[i]; } for i in 1..3 { s += a[i + 1] + a[i - 1]; } return s; }
fn outer() -> i64 { var a: i64[3]; fn init() { for i in 3 { a[i] = 4; } } init(); return a[0] + a[2]; }
fn brk(n: i64) -> i64 { var a: i64[4]; a[0] = 1; for i in 1..4 { if i == n { break; } a[i] = a[i - 1] * 2; } return a[0]; }
fn slices() -> i64 { var a: i64[3]; for i in 3 { a[i] = i + 1; } let s = a[..]; return s[2] + s.len; }
fn inc() -> i64 { var a: i64[3]; a[1] = 4; a[1]++; a[1] += 2; let r = &a[1]; return r; }

// The rest of a row, then the row, then the whole.
fn rows() -> i64 {
    var a: i64[2][2];
    var s = 0;
    for i in 2 {
        a[i][0] = i;
        s += a[i][0];
        a[i][1] = 5;
        for x in a[i] { s += x; }
    }
    return s + a[1][1];
}
// The array of one iteration is no part of the next one's.
fn anew() -> i64 {
    var s = 0;
    for k in 3 {
        var a: i64[2];
        a[1] = k;
        s += a[1];
        a[0] = s;
        for x in a { s += x; }
    }
    return s;
}

// Each field in turn, by name.
fn zeroed() -> V3 {
    var v: V3;
    const for <N, A> in fields<V3> { v.A = 0.5; }
    return v;
}

fn main() {
    print(whole()); print(field());
    print(mat([[1.0, 2.0, 0.0], [0.0, 1.0, 0.0], [0.0, 0.0, 1.0]], [[1.0, 0.0, 0.0], [3.0, 1.0, 0.0], [0.0, 0.0, 1.0]]));
    print(colmajor()); print(flat()); print(pairs()); print(back()); print(sched()); print(fib());
    print(prefix([1, 2, 3, 4, 5])); print(dp()); print(gen([7, 8, 9]), gen([0.5, 1.5])); print(lens());
    print(branches(true), " ", branches(false)); print(cont()); print(parts()); print(unrolled());
    print(upto()); print(some()); print(outer()); print(brk(2)); print(slices()); print(inc()); print(rows());
    print(anew()); print(zeroed());
}
