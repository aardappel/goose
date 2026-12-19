// A division whose operands are the same in every iteration, done only in
// the iterations a condition picks, with the result as an index: the loop
// shape of C compiler bug [clang-uniform-division] (test/cc_bugs/README.md).
// LLVM's loop vectorizer computes such a division only where the first lane
// of a vector takes the branch and gives every lane that lane's result, so
// with the first lane off and others on, the other lanes read at whatever
// index a register held. GS_DIVQ in runtime.h keeps the vectorizer off these
// loops. The pattern p turns off the first lane of every vector of p or a
// multiple of p iterations; the functions are `simd fn`s so that clang
// builds them for AVX-512, the one level at which it vectorizes them unasked.

import std;

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

// A remainder under an if.
simd fn rem_under_if(out: u8[:], c: u16[:], a: u32[:], n: i64) {
    assert(c.len == out.len);
    for i in out.len {
        var r: u8 = 0;
        if c[i] > 4 {
            if a[14 % n] <= 4 { r = 1; }
        }
        out[i] = r;
    }
}

// A remainder by an array's length after a continue.
simd fn rem_after_continue(out: u32[:], c: u16[:], a: u32[:], m: i64) {
    assert(c.len == out.len);
    for i in out.len {
        out[i] = 1;
        if c[i] <= 4 { continue; }
        out[i] = a[m % a.len] + 2;
    }
}

// An unsigned quotient, two deep in conditions.
simd fn quotient(out: u32[:], c: u16[:], a: u32[:], d: u64) {
    assert(c.len == out.len);
    for i in out.len {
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

fn main() {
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
