// Specializations that Goose's IR inliner cannot splice (bound function-value
// callees, long-distance return targets, self-relative named results, calls
// from recursive functions, calls past MAXNEST, global initializers, and
// enum-dispatched overloads) still ask the C compiler to inline them via
// GS_INLINE when declared `inline fn`, small outside a recursive cycle, or
// single-use up to ONCEMAX outside cold/deferred branches, while MergeSpecs
// keeps identical GS_INLINE copies deduplicated to one C function. Cold
// large helpers stay GS_NOINLINE, large plain helpers and plain helpers
// called only from a recursive cycle stay plain static, and functions with a
// non-outlined `simd for` (including one inlined into a `par for` iterator)
// keep their multi-versioned dispatch without GS_INLINE.

root struct Big {
    a: i64[>..] = [],
    b: i64[>..] = [],
    c: i64[>..] = [],
    d: i64[>..] = [],
    x: i64      = 0,
}

var g_log_enabled: bool    = false;
var g_logged:      u8[>..] = [];

fn write_line<F>(tag: i64) {
    var buf: u8[..512] = [];
    var v = tag;
    for k in 2 {
        if v % 2 == 0 { buf.append("a"); v += 1; } else { buf.append("b"); v += 2; }
        if v % 3 == 0 { buf.append("c"); v += 3; } else { buf.append("d"); v += 4; }
        if v % 5 == 0 { buf.append("e"); v += 5; } else { buf.append("f"); v += 6; }
        if v % 7 == 0 { buf.append("g"); v += 7; } else { buf.append("h"); v += 8; }
        if v % 11 == 0 { buf.append("i"); v += 9; } else { buf.append("j"); v += 10; }
        if v % 13 == 0 { buf.append("k"); v += 11; } else { buf.append("l"); v += 12; }
    }
    F(buf);
    if buf.len > 0 {
        if g_logged.len > 0 { g_logged.push(','); }
        g_logged.append(buf[buf.len - 2..]);
    }
}

fn log_debug<F>(tag: i64) {
    guard !g_log_enabled else { write_line(tag, F); return; }
}

struct Off {}
struct On {}
struct Other {}

// Over ONCEMAX (200) nodes: qualifies for GS_INLINE only because of `inline fn`.
inline fn big_inline<T>(big: Big&, v: i64) -> i64 {
    var acc = v;
    for i in 2 {
        acc += big.x + i;
        big.x += 1;
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
        if acc % 19 == 0 { acc += 15; } else { acc += 16; }
        if acc % 23 == 0 { acc += 17; } else { acc += 18; }
        if acc % 29 == 0 { acc += 19; } else { acc += 20; }
        if acc % 31 == 0 { acc += 21; } else { acc += 22; }
        if acc % 37 == 0 { acc += 23; } else { acc += 24; }
        if acc % 41 == 0 { acc += 25; } else { acc += 26; }
        if acc % 43 == 0 { acc += 27; } else { acc += 28; }
    }
    log_debug(2) { out: u8[..512]& => format(out, acc % 100); };
    return acc;
}

// Plain twin of big_inline (> ONCEMAX): stays plain static, merged to 1 C fn.
fn big_plain<T>(big: Big&, v: i64) -> i64 {
    var acc = v;
    for i in 2 {
        acc += big.x + i;
        big.x += 1;
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
        if acc % 19 == 0 { acc += 15; } else { acc += 16; }
        if acc % 23 == 0 { acc += 17; } else { acc += 18; }
        if acc % 29 == 0 { acc += 19; } else { acc += 20; }
        if acc % 31 == 0 { acc += 21; } else { acc += 22; }
        if acc % 37 == 0 { acc += 23; } else { acc += 24; }
        if acc % 41 == 0 { acc += 25; } else { acc += 26; }
        if acc % 43 == 0 { acc += 27; } else { acc += 28; }
    }
    log_debug(3) { out: u8[..512]& => format(out, acc % 100); };
    return acc;
}

// Between NCU (96) and ONCEMAX (200) nodes, single-use per specialization:
// qualifies for GS_INLINE via the single-use rule without `inline fn`.
fn once_inner<T>(big: Big&, v: i64) -> i64 {
    var acc = v;
    for i in 2 {
        acc += big.x + i;
        big.x += 1;
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    log_debug(4) { out: u8[..512]& => format(out, acc % 100); };
    return acc;
}

fn outer<T>(big: Big&, v: i64) -> i64 {
    var r = big_inline<T>(big, v) + big_plain<T>(big, v) + once_inner<T>(big, v);
    const if same<T, On> { r += 100; }
    return r;
}

// Cold multi-return helper (> NCU, single-use in guard else): gets GS_NOINLINE.
fn cold_pair(v: i64) -> i64, i64 {
    var acc = v;
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    return acc, acc + 1;
}

fn guarded_pair(v: i64) -> i64 {
    guard v >= 0 else {
        let a, b = cold_pair(v);
        return a + b;
    }
    return v;
}

// Mixed-use identical specializations (96..200 nodes): <Off> has 1 use
// (cinline_once) and <On> has 2 uses (plain), so MergeSpecs still collapses
// them into one plain static C function.
fn mixed_pair<T>(v: i64) -> i64, i64 {
    var acc = v;
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    return acc, acc + 1;
}

// Cold simd fn (> NCU, single-use in guard else): must keep its SIMD versions
// without getting a mismatched GS_NOINLINE prototype.
simd fn cold_simd(v: i64) -> i64, i64 {
    var acc = v;
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    return acc, acc + 1;
}

fn guarded_simd(v: i64) -> i64 {
    guard v >= 0 else {
        let a, b = cold_simd(v);
        return a + b;
    }
    return v;
}

// Per-group reconciliation: <Off> (1 use, cinline_once) and <On> (loop call,
// strong cinline) have identical bodies and merge into 1 GS_INLINE function
// even though <Other> (2 uses, plain) has an unrelated body.
fn tri_pair<T>(v: i64) -> i64, i64 {
    var acc = v;
    const if same<T, Other> { acc += 77; }
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    return acc, acc + 1;
}

// Cold single-use GS_NOINLINE (<Off>) + plain multi-use (<On>) with identical
// bodies collapse into one plain static C function.
fn cold_mixed<T>(v: i64) -> i64, i64 {
    var acc = v;
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        if acc % 17 == 0 { acc += 13; } else { acc += 14; }
    }
    return acc, acc + 1;
}

fn guarded_cold_mixed(v: i64) -> i64 {
    guard v >= 0 else {
        let a, b = cold_mixed<Off>(v);
        return a + b;
    }
    return v;
}

// Cold single-return helper containing a `simd for` (between NCU and ONCEMAX):
// must stay out of line from host_cold_simd (keeping host_cold_simd plain)
// while keeping its own SIMD versions without GS_NOINLINE.
fn cold_simd_loop(xs: const i64[:]) -> i64 {
    var acc = 0;
    simd for x in xs { acc += x; }
    for i in 2 {
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc % 7 == 0 { acc += 7; } else { acc += 8; }
        if acc % 11 == 0 { acc += 9; } else { acc += 10; }
        if acc % 13 == 0 { acc += 11; } else { acc += 12; }
    }
    return acc;
}

fn host_cold_simd(xs: const i64[:], flag: bool) -> i64 {
    guard !flag else { return cold_simd_loop(xs); }
    var s = xs.len;
    for i in 2 {
        if s % 2 == 0 { s += 1; } else { s += 2; }
        if s % 3 == 0 { s += 3; } else { s += 4; }
        if s % 5 == 0 { s += 5; } else { s += 6; }
        if s % 7 == 0 { s += 7; } else { s += 8; }
        if s % 11 == 0 { s += 9; } else { s += 10; }
        if s % 13 == 0 { s += 11; } else { s += 12; }
    }
    return s;
}

inline fn scan_inline<T>(xs: i64[:]) -> i64 {
    fn reject_cold(x: i64) {
        var acc = x;
        for k in 2 {
            if acc % 2 == 0 { acc += 1; } else { acc += 2; }
            if acc % 3 == 0 { acc += 3; } else { acc += 4; }
            if acc % 5 == 0 { acc += 5; } else { acc += 6; }
            if acc % 7 == 0 { acc += 7; } else { acc += 8; }
            if acc % 11 == 0 { acc += 9; } else { acc += 10; }
            if acc % 13 == 0 { acc += 11; } else { acc += 12; }
        }
        if acc != 0 { return x * 10 from scan_inline; }
    }
    for x in xs {
        guard x >= 0 else { reject_cold(x); return -1; }
    }
    return xs.len;
}

fn run_scan<T>(xs: i64[:]) -> i64 {
    var r = scan_inline<T>(xs);
    const if same<T, On> { r += 1000; }
    return r;
}

struct RelNode {
    v:    i64,
    next: RelNode&<u32>?,
}

inline fn make_rel(a: i64, b: i64) -> RelNode[] {
    var out: RelNode[>..] = [];
    out.push(RelNode { v: a, next: null });
    out.push(RelNode { v: b, next: out[0] });
    return out;
}

inline fn rec_inline(x: i64) -> i64 {
    return x * 3 + 1;
}

fn rec_plain_pair(x: i64) -> i64, i64 {
    return x + 1, x * 2;
}

recursive fn rec_walk(n: i64) -> i64 {
    if n <= 0 { return 0; }
    let a, b = rec_plain_pair(n);
    return rec_inline(n) + a + b + rec_walk(n - 1);
}

inline fn deep_inline(x: i64) -> i64 {
    if x >= 0 {
        if x >= 0 {
            if x >= 0 {
                if x >= 0 {
                    return x + 7;
                }
            }
        }
    }
    return x;
}

inline fn nest_7(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => deep_inline(x + 1),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_6(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_7(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_5(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_6(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_4(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_5(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_3(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_4(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_2(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_3(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

inline fn nest_1(x: i64) -> i64 {
    return match x % 1 {
        0 => match x % 1 {
            0 => match x % 1 {
                0 => match x % 1 {
                    0 => nest_2(x),
                    _ => 0,
                },
                _ => 0,
            },
            _ => 0,
        },
        _ => 0,
    };
}

// Global-initializer fallback for inline fn with nested call.
inline fn init_inline(n: i64) -> i64 {
    var acc = n;
    fn step() {
        var t = acc;
        for i in 2 {
            if t % 2 == 0 { t += 1; } else { t += 2; }
            if t % 3 == 0 { t += 3; } else { t += 4; }
            if t % 5 == 0 { t += 5; } else { t += 6; }
            if t % 7 == 0 { t += 7; } else { t += 8; }
            if t % 11 == 0 { t += 9; } else { t += 10; }
            if t % 13 == 0 { t += 11; } else { t += 12; }
            if t % 17 == 0 { t += 13; } else { t += 14; }
        }
        acc = t;
    }
    step();
    step();
    return acc;
}

var g_init: i64 = init_inline(4);

// Non-outlined `simd for` (and one inlined into an outlined `par for`
// iterator) must keep EmitSimdVersions dispatch without GS_INLINE.
inline fn simd_inline_pair(xs: const i64[:]) -> i64, i64 {
    var sum = 0;
    simd for x in xs { sum += x; }
    return sum, xs.len;
}

fn size_simd(n: i64) -> i64 {
    var count = 0;
    simd for i in n { count += i; }
    return count;
}

inline fn fork_simd_iter(n: i64) -> i64 {
    var sum = 0;
    par for i in size_simd(n) { sum += i; }
    return sum;
}

var g_fork: i64 = fork_simd_iter(5);

// Explicit `inline fn` invoked through enum dispatch gets GS_INLINE.
enum Kind { A, B }
inline fn disp_inline(k: Kind.A, x: i64) -> i64 { x + 10 }
inline fn disp_inline(k: Kind.B, x: i64) -> i64 { x + 20 }

fn main() {
    var big = Big {};
    big.a.push(1);
    if big.a.len == 1 { g_log_enabled = true; }
    print(outer<Off>(big, 5) + outer<On>(big, 6));
    print(g_logged);
    print(guarded_pair(-3), " ", guarded_pair(4));
    let ma1, mb1 = mixed_pair<Off>(2);
    let ma2, mb2 = mixed_pair<On>(3);
    let ma3, mb3 = mixed_pair<On>(4);
    print(ma1 + mb1 + ma2 + mb2 + ma3 + mb3, " ", guarded_simd(-2));

    let ta1, tb1 = tri_pair<Off>(1);
    var tsum = ta1 + tb1;
    for i in 2 {
        let ta2, tb2 = tri_pair<On>(i);
        tsum += ta2 + tb2;
    }
    let ta3, tb3 = tri_pair<Other>(2);
    let ta4, tb4 = tri_pair<Other>(3);
    let cm1, cm2 = cold_mixed<On>(5);
    let cm3, cm4 = cold_mixed<On>(6);
    print(tsum + ta3 + tb3 + ta4 + tb4, " ", guarded_cold_mixed(-1) + cm1 + cm2 + cm3 + cm4);

    var pos: i64[>..] = [1, 2, 3];
    var neg: i64[>..] = [1, -4, 3];
    print(host_cold_simd(pos, false), " ", host_cold_simd(pos, true));
    print(run_scan<Off>(pos), " ", run_scan<On>(neg));

    var rnodes = make_rel(10, 20);
    let rnext = rnodes[1].next;
    print(rnodes[1].v, " ", if rnext { rnext.v } else { 0 });

    print(rec_walk(4));
    print(nest_1(big.x));
    print(g_init, " ", g_fork);

    let s, n = simd_inline_pair(pos);
    print(s, " ", n);

    var k = Kind.A;
    if big.a.len == 2 { k = Kind.B; }
    print(disp_inline(k, 7));
}
