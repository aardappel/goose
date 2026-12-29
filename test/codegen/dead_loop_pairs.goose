// all-levels
// Two loops in a row that run the same number of times, where nothing uses
// what the first one computes: MSVC up to 19.51 stops on them with an internal
// error unless GS_MSVC_BUG_LOOP_END (runtime.h) stands between them, C
// compiler bug [msvc-dead-loop-guard] of test/cc_bugs. Each function has such
// a pair in another place. That this compiles is most of the test.

import std;

fn slices(xs: i64[:]) -> i64 {
    var s = 0;
    var m = 1;
    for x in xs { s += x; }
    for x in xs { m ^= x; }
    return m;
}

fn constants(k: i64) -> i64 {
    var s = 0;
    var m = 0;
    for i in 100 { s += i * k; }
    for i in 100 { m = max(m, i * k); }
    return m;
}

fn fixed(a: i64[64]&) -> i64 {
    var s = 0;
    var m = 100;
    for x in a { s += x; }
    for x in a { m = min(m, x); }
    return m;
}

fn whiles(n: i64) -> i64 {
    var s = 0;
    var m = 0;
    var i = 0;
    while i < n { s += i * 3; i++; }
    var j = 0;
    while j < n { m ^= j * 5; j += 1; }
    return m;
}

fn floats(fs: f64[:]) -> f64 {
    var s = 0.0;
    var m = 100.0;
    for x in fs { s += x; }
    for x in fs { m = min(m, x); }
    return m;
}

// The first loop is the end of a function that is inlined, whose result is
// not used.
fn total(xs: i64[:]) -> i64 {
    var s = 0;
    for x in xs { s += x; }
    return s;
}

fn after_call(xs: i64[:]) -> i64 {
    var s = 0;
    var m = 1;
    s = total(xs);
    for x in xs { m ^= x; }
    return m;
}

// The loops are apart only while a condition holds, which is a constant once
// the function is inlined.
fn under_condition(xs: i64[:], some: bool, out: i64[1]&) -> i64 {
    var s = 0;
    var m = 1;
    for x in xs { s += x; }
    if some { out[0] = s; }
    for x in xs { m ^= x; }
    return m;
}

// The second loop and an inlined call run on the way out of the return.
fn deferred(xs: i64[:], out: i64[1]&) -> i64 {
    var s = 0;
    var m = 1;
    defer {
        for x in xs { m ^= x; }
        out[0] = max(0, m);
    }
    for x in xs { s += x; }
    return xs.len;
}

// One of two results is used.
fn sum_and_most(xs: i64[:]) -> i64, i64 {
    var s = 0;
    var m = 0;
    for x in xs { s += x; }
    for x in xs { m = max(m, x); }
    return s, m;
}

// A countdown whose C loop counts up.
recursive fn countdown(xs: f32[:]) -> f32 {
    if xs.len > 1000 { return countdown(xs[..1000]); }
    var s: f32 = 0.0;
    var m: f32 = 100.0;
    var i = xs.len;
    while i > 0 { i--; s += xs[i]; }
    for x in xs { m = min(m, x); }
    return m;
}

fn main() {
    // The distance between the endpoints exceeds the largest signed count.
    var visits = 0;
    for i in -9223372036854775808..9223372036854775807 { visits++; break; }
    for i in 9223372036854775807..-9223372036854775808 { visits++; }
    assert(visits == 1);
    var xs: i64[..32] = [];
    for i in 20 { xs.push(i * 7 & 15); }
    var a: i64[64] = [9; 64];
    a[xs.len] = 4;
    let fs = [2.5, 0.5, 3.0];
    var out = [0];
    let _, most = sum_and_most(xs[..]);
    assert(slices(xs[..]) == 13);
    assert(constants(xs.len) == 1980);
    assert(fixed(a) == 4);
    assert(whiles(xs.len) == 64);
    assert(floats(fs[..]) == 0.5);
    assert(after_call(xs[..]) == 13);
    assert(under_condition(xs[..], false, out) == 13 && out[0] == 0);
    assert(deferred(xs[..], out) == 20 && out[0] == 13);
    assert(most == 15);
    var vs: f32[3] = [2.5, 0.5, 3.0];
    assert(countdown(vs[..]) == 0.5);
    print("dead loop pairs: ok");
}
