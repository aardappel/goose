// A division whose operands are the same in every iteration, done only in
// the iterations a condition picks, with the result as an index. LLVM's loop
// vectorizer (clang 17 and later, and 4 to 11) computes such a division only
// where the first lane of a vector takes the branch and gives every lane
// that lane's result, so with the first lane off and others on the other
// lanes read at whatever index a register held (GS_DIVQ in runtime.h,
// C compiler bug [clang-uniform-division] of test/cc_bugs). The pattern p turns off the first
// lane of every vector of p or a multiple of p iterations.

import std;

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

// A remainder under an if.
fn rem_under_if(out: distinct u8[:], c: const u16[:], a: const u32[:], n: i64) {
    simd for i in out.len {
        var r: u8 = 0;
        if c[i] > 4 {
            if a[14 % n] <= 4 { r = 1; }
        }
        out[i] = r;
    }
}

// A remainder by an array's length after a continue.
fn rem_after_continue(out: distinct u32[:], c: const u16[:], a: const u32[:], m: i64) {
    simd for i in out.len {
        out[i] = 1;
        if c[i] <= 4 { continue; }
        out[i] = a[m % a.len] + 2;
    }
}

// An unsigned quotient, two deep in conditions.
fn quotient(out: distinct u32[:], c: const u16[:], a: const u32[:], d: u64) {
    simd for i in out.len {
        var r: u32 = 3;
        if c[i] > 4 {
            if c[i] < 100 {
                let k = 55 / d;
                r = a[k as! i64] * 2;
            }
        }
        out[i] = r;
    }
}

// The divisor is positive in the lanes that reach the division. Where no
// lane reaches it, the common divisor may be zero. A varying divisor may
// also be zero in just the lanes that take the other arm.
fn guarded(out: i64[:], d: i64) {
    simd for i in out.len {
        if i % 2 == 0 && d > 0 { out[i] = i / d; }
        let k = i % 3;
        let base = out[i];
        out[i] = if k > 0 { i % k } else { base };
    }
}

fn main() {
    var out: i64[19] = [42; 19];
    for d in [3, 0, 4, 0] { guarded(out, d); }
    for x, i in out {
        let base = if i % 2 == 0 { i / 4 } else { 42 };
        let k = i % 3;
        assert(x == (if k > 0 { i % k } else { base }));
    }
    for n in [5, 8, 16, 37, 64, 100] {
        for p in [2, 4, 8, 16, 32, 64] {
            var c: u16[>..] = [];
            var a: u32[>..] = [];
            for i in n {
                c.push(if i % p == 0 { 0 } else { 9 });
                a.push((i % 5) as! u32);
            }
            // Only the index every lane should read holds a 9.
            a[14 % n] = 9;
            a[(n * 3 + 1) % n] = 9;
            a[55 / 13] = 9;
            var o8: u8[>..] = [];
            var o32: u32[>..] = [];
            o8.resize(n, 0);
            o32.resize(n, 0);
            var h: u64 = 14695981039346656037;
            rem_under_if(o8, c, a, n);
            for v in o8 { h = fnv(h, v); }
            rem_after_continue(o32, c, a, n * 3 + 1);
            for v in o32 { h = fnv(h, v); }
            quotient(o32, c, a, 13);
            for v in o32 { h = fnv(h, v); }
            print(n, " ", p, ": ", h);
        }
    }
}
