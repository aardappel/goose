// Which loops with a reduction run in lanes, and where (docs/parallel_loops.md
// §7.8): what `--simd-report` says of each is test/expected/
// spmd_reduce_where.report, and its first loop, which has no reduction, runs
// in lanes everywhere.

import std;

fn main() {
    var xs: i32[>..] = [];
    var ys: i32[>..] = [];
    var fs: f32[>..] = [];
    var ds: f64[>..] = [];
    var ts: i32[>..] = [];
    for i in 1000 {
        xs.push(((i * 7919) % 1009) as! i32);
        fs.push((i % 97) / 4.0);
        ds.push((i % 89) / 8.0);
        ts.push((i * 3) as! i32);
    }
    ys.resize(1000, 0);

    simd for x, i in xs { ys[i] = x * 3 + 1; }

    // A body a C compiler may vectorize too.
    var total = 0;
    simd for x in xs { if x > 100 { total += x; } }
    // A loop per lane.
    var steps = 0;
    simd for x in xs { var t = x; while t > 1 { t = t >> 1; steps++; } }
    // Lookups and little else; and lookups with some work.
    var picked: i32 = 0;
    simd for x in xs { picked += ts[x & 511]; }
    var worked: i32 = 0;
    simd for x, i in xs { worked += (ts[x & 511] * ys[i] + x) ^ (x * 5); }
    // Nothing but a statement that runs lane by lane.
    var kinds = 0;
    simd for x in xs { match x & 3 { 0 => { kinds += x; }, 1 => { kinds += 7; }, _ => {} } }
    // Floats, of a width with four lanes in 128 bits and of one with two.
    reduce var narrow: f32 = 0.0;
    simd for f in fs { narrow += f; }
    reduce var wide = 0.0;
    par simd for d in ds { wide += d; }

    // The match runs lane by lane, the trailing if in lanes.
    var both = 0;
    simd for x in xs {
        match x & 3 { 0 => { both += x; }, _ => {} };
        if (x & 3) == 1 { both += 7; }
    }
    assert(both == kinds);

    print(ys[999], " ", total, " ", steps, " ", picked, " ", worked, " ", kinds, " ", narrow, " ", wide);
}
