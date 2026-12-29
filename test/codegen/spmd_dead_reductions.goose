// par-test
// Loops with several reductions of which only the last is used. What the
// chunks or blocks of such a loop computed is combined in short loops one
// after another, which are then such pairs as in dead_loop_pairs.goose:
// C compiler bug [msvc-dead-loop-guard] of test/cc_bugs.

import std;

fn chunks(fs: const f32[:]) -> f32 {
    reduce var s: f32 = 0.0;
    reduce var m: f32 = 100.0;
    par for f in fs {
        s += f;
        m = min(m, f);
    }
    return m;
}

fn lanes(fs: const f32[:]) -> f32 {
    reduce var s: f32 = 0.0;
    reduce var m: f32 = 100.0;
    simd for f in fs {
        s += f;
        m = min(m, f);
    }
    return m;
}

fn chunks_of_lanes(fs: const f32[:]) -> f32 {
    reduce var s: f32 = 0.0;
    reduce var m: f32 = 0.0;
    par simd for f in fs {
        s += f;
        m = max(m, f);
    }
    return m;
}

fn main() {
    var fs: f32[..4000] = [];
    for i in 4000 { fs.push(0.25 + (i * 11 & 255)); }
    assert(chunks(fs[..]) == 0.25);
    assert(lanes(fs[..]) == 0.25);
    assert(chunks_of_lanes(fs[..]) == 255.25);
    print("dead reductions: ok");
}
