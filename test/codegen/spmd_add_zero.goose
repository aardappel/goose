// 0 + x in a `simd for` lowered to lanes, with x -0.0 in some lanes: the
// sum is +0.0, so 1 / sum is inf. MSVC folds a vector add of a constant
// +0.0 to its other operand (test/spmd_fuzz_issues/MSVC_REPORT_add_zero.md),
// so the lane layer's float splats and zeros are integer broadcasts it does
// not take for zeros (scripts/gen_spmd_intrin.py, Reg.fzero_hidden).

import std;
import math;

struct V2d { x: f64, y: f64 }

fn plain(o: distinct f64[:], a: const f64[:]) {
    let k: i32 = 0;
    simd for i in o.len { o[i] = k + sqrt(a[i]); }
}

// The sum goes on to fmod, lane by lane.
fn remainder(o: distinct f64[:], a: const f64[:]) {
    let k: i32 = 0;
    simd for i in o.len { o[i] = (k + sqrt(a[i])) % 7.5; }
}

fn narrow(o: distinct f32[:], a: const f64[:]) {
    simd for i in o.len { o[i] = 0.0 + (a[i] as f32); }
}

// A struct's sum member by member.
fn fields(s: distinct V2d[:]) {
    let k: u32 = 0;
    simd for i in s.len { s[i] = V2d { k, 1.0 } + s[i]; }
}

fn main() {
    var a: f64[>..] = [];
    var o: f64[>..] = [];
    var p: f32[>..] = [];
    var s: V2d[>..] = [];
    for i in 37 {
        a.push(if i % 3 == 0 { -0.0 } else { i * 0.5 });
        o.push(0.0);
        p.push(0.0);
        s.push(V2d { if i % 2 == 0 { -0.0 } else { 1.0 }, 2.0 });
    }
    plain(o, a);
    print("plain ", 1.0 / o[0], " ", 1.0 / o[3], " ", 1.0 / o[33]);
    remainder(o, a);
    print("remainder ", 1.0 / o[0], " ", 1.0 / o[3], " ", 1.0 / o[33]);
    narrow(p, a);
    print("narrow ", 1.0 / p[0], " ", 1.0 / p[3], " ", 1.0 / p[33]);
    fields(s);
    print("fields ", 1.0 / s[0].x, " ", 1.0 / s[2].x, " ", 1.0 / s[36].x);
}
