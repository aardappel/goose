// What a loop costs as a compute dispatch through gfx, beside the same loop
// on the CPU as a plain `for`, a `simd for` and a `par simd for`
// (docs/design/gpu.md). The compute shaders are written by hand in GLSL, the
// way a program writes one today. Two kernels:
//
// * a map with a fixed amount of float work per element, `v = r * v * (1 - v)`
//   taken `steps` times, so the work is the element count times `steps` and
//   the data moved is 4 bytes in and 4 bytes out per element;
// * the accelerations of n bodies on each other, where the work is n * n and
//   the data moved is 16 bytes in and 16 out per body.
//
// Timed apart: opening the device, making a pipeline, and per kernel the
// upload, the dispatch and the read back, each waited for, and then the three
// together as a loop would pay for them.
//
// Build and run (from this directory):
//   goose build gpu_cost.goose && ./gpu_cost
// SDL_GPU_DRIVER=vulkan in the environment picks Vulkan where Direct3D 12 is
// the default.
import std;
import os;
import vec;
import gfx;

let R:   f32 = 3.7;
let EPS: f32 = 0.01;

fn map_plain(xs: const f32[:], ys: distinct f32[:], steps: i64) {
    assert(xs.len == ys.len);
    for &y, i in ys {
        var v = xs[i];
        for s in steps { v = R * v * (1.0 - v); }
        y = v;
    }
}

fn map_simd(xs: const f32[:], ys: distinct f32[:], steps: i64) {
    assert(xs.len == ys.len);
    simd for &y, i in ys {
        var v = xs[i];
        for s in steps { v = R * v * (1.0 - v); }
        y = v;
    }
}

fn map_par(xs: const f32[:], ys: distinct f32[:], steps: i64) {
    assert(xs.len == ys.len);
    par simd for &y, i in ys {
        var v = xs[i];
        for s in steps { v = R * v * (1.0 - v); }
        y = v;
    }
}

// The uniform block of both shaders: 16 bytes, which std140 leaves as they
// are.
struct Params { count: u32, width: u32, steps: u32, k: f32 }

let map_cs = embed_shader("comp", """
    layout(local_size_x = 64) in;
    layout(std430, set = 0, binding = 0) readonly buffer In { float xs[]; };
    layout(std430, set = 1, binding = 0) buffer Out { float ys[]; };
    layout(set = 2, binding = 0) uniform Params { uint count; uint width; uint steps; float r; };
    void main() {
        uint i = gl_GlobalInvocationID.y * width + gl_GlobalInvocationID.x;
        if (i < count) {
            float v = xs[i];
            for (uint s = 0u; s < steps; s++) v = r * v * (1.0 - v);
            ys[i] = v;
        }
    }
    """);

// A body is a float4: its position, and its mass in w.
fn bodies_plain(ps: const float4[:], acc: distinct float4[:]) {
    assert(ps.len == acc.len);
    for &a, i in acc {
        let p = ps[i];
        var sx: f32 = 0.0;
        var sy: f32 = 0.0;
        var sz: f32 = 0.0;
        for q in ps {
            let dx = q.x - p.x;
            let dy = q.y - p.y;
            let dz = q.z - p.z;
            let d2 = dx * dx + dy * dy + dz * dz + EPS;
            let f = q.w / (d2 * sqrt(d2));
            sx += dx * f;
            sy += dy * f;
            sz += dz * f;
        }
        a = float4 { sx, sy, sz, 0.0 };
    }
}

fn bodies_par(ps: const float4[:], acc: distinct float4[:]) {
    assert(ps.len == acc.len);
    par simd for &a, i in acc {
        let p = ps[i];
        var sx: f32 = 0.0;
        var sy: f32 = 0.0;
        var sz: f32 = 0.0;
        for q in ps {
            let dx = q.x - p.x;
            let dy = q.y - p.y;
            let dz = q.z - p.z;
            let d2 = dx * dx + dy * dy + dz * dz + EPS;
            let f = q.w / (d2 * sqrt(d2));
            sx += dx * f;
            sy += dy * f;
            sz += dz * f;
        }
        a = float4 { sx, sy, sz, 0.0 };
    }
}

let bodies_cs = embed_shader("comp", """
    layout(local_size_x = 64) in;
    layout(std430, set = 0, binding = 0) readonly buffer In { vec4 ps[]; };
    layout(std430, set = 1, binding = 0) buffer Out { vec4 acc[]; };
    layout(set = 2, binding = 0) uniform Params { uint count; uint width; uint steps; float eps; };
    void main() {
        uint i = gl_GlobalInvocationID.y * width + gl_GlobalInvocationID.x;
        if (i < count) {
            vec4 p = ps[i];
            float sx = 0.0;
            float sy = 0.0;
            float sz = 0.0;
            for (uint j = 0u; j < count; j++) {
                vec4 q = ps[j];
                float dx = q.x - p.x;
                float dy = q.y - p.y;
                float dz = q.z - p.z;
                float d2 = dx * dx + dy * dy + dz * dz + eps;
                float f = q.w / (d2 * sqrt(d2));
                sx += dx * f;
                sy += dy * f;
                sz += dz * f;
            }
            acc[i] = vec4(sx, sy, sz, 0.0);
        }
    }
    """);

// One dispatch over n elements. A dispatch has at most 65535 groups per
// dimension, so a long array takes rows of groups.
fn run_gpu(pipe: gfx::ComputePipeline, input: gfx::Buffer, output: gfx::Buffer, n: i64,
           steps: i64, k: f32) {
    let groups = (n + 63) / 64;
    let gx = min(groups, 16384);
    let gy = (groups + gx - 1) / gx;
    let rw: gfx::Buffer[1] = [output];
    gfx::begin_compute(rw);
    gfx::bind(pipe);
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, input);
    gfx::uniforms(gfx::COMPUTE, 0, Params { count: n as u32, width: (gx * 64) as u32,
                                            steps: steps as u32, k: k });
    gfx::dispatch(gx, gy, 1);
    gfx::end_compute();
}

struct GpuTimes { up: f64, run: f64, down: f64, whole: f64 }

// The best of `rounds` of each phase for one input of `data` and a result of
// the same size, left in `raw`. Each phase takes its rounds in a row: a
// dispatch right after an upload is slower than one after another dispatch.
fn time_gpu(pipe: gfx::ComputePipeline, data: const u8[:], raw: u8[:], n: i64, steps: i64,
            k: f32, rounds: i64) -> GpuTimes {
    let input = gfx::buffer(gfx::BUFFER_COMPUTE_READ, data.len, "");
    let output = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, data.len, "");
    var best = GpuTimes { 1.0e9, 1.0e9, 1.0e9, 1.0e9 };
    for round in rounds {
        let t = clock();
        gfx::update_buffer(input, data);
        gfx::flush();
        best.up = min(best.up, clock() - t);
    }
    for round in rounds {
        let t = clock();
        run_gpu(pipe, input, output, n, steps, k);
        gfx::flush();
        best.run = min(best.run, clock() - t);
    }
    for round in rounds {
        let t = clock();
        gfx::read_buffer(output, 0, raw);
        best.down = min(best.down, clock() - t);
    }
    for round in rounds {
        let t = clock();
        gfx::update_buffer(input, data);
        run_gpu(pipe, input, output, n, steps, k);
        gfx::read_buffer(output, 0, raw);
        best.whole = min(best.whole, clock() - t);
    }
    gfx::release(input);
    gfx::release(output);
    best
}

fn ms(note: u8[>..]&, seconds: f64) {
    format_flt(note, seconds * 1000.0, if seconds < 0.0995 { 2 } else { 0 });
}

fn gpu_columns(note: u8[>..]&, g: GpuTimes) {
    format(note, " | gpu up ");
    ms(note, g.up);
    format(note, ", run ");
    ms(note, g.run);
    format(note, ", down ");
    ms(note, g.down);
    format(note, ", whole ");
    ms(note, g.whole);
    format(note, " ms");
}

fn map_row(n: i64, steps: i64, pipe: gfx::ComputePipeline) {
    var xs:   f32[>..] = [];
    var ys:   f32[>..] = [];
    var want: f32[>..] = [];
    for i in n { xs.push(((i * 7919) % 10007 + 1) / 10009.0); }
    ys.resize(n, 0.0);
    want.resize(n, 0.0);
    // Each kind of loop takes its rounds in a row, so that the pool's threads
    // are awake for the forks after the first.
    let work = n * (steps + 4);
    let rounds = clamp(2000000000 / work, 5, 200);
    var t = clock();
    map_plain(xs, want, steps);
    var t_plain = clock() - t;
    for round in clamp(200000000 / work, 0, 50) {
        t = clock();
        map_plain(xs, ys, steps);
        t_plain = min(t_plain, clock() - t);
    }
    var t_simd = 1.0e9;
    for round in rounds {
        t = clock();
        map_simd(xs, ys, steps);
        t_simd = min(t_simd, clock() - t);
    }
    var t_par = 1.0e9;
    for round in rounds {
        t = clock();
        map_par(xs, ys, steps);
        t_par = min(t_par, clock() - t);
    }
    var lanes_differ = 0;
    for i in n {
        if ys[i] != want[i] { lanes_differ++; }
    }
    var raw: u8[>..] = [];
    raw.resize(n * 4, 0);
    let g = time_gpu(pipe, bytes_of(xs), raw, n, steps, R, clamp(rounds, 10, 30));
    var got: f32[>..] = [];
    gfx::append_as(raw, got);
    var gpu_differ = 0;
    for i in n {
        if got[i] != want[i] { gpu_differ++; }
    }
    var note: u8[>..] = [];
    format(note, "map ", n, " x ", steps, ": for ");
    ms(note, t_plain);
    format(note, ", simd ");
    ms(note, t_simd);
    format(note, ", par simd ");
    ms(note, t_par);
    gpu_columns(note, g);
    format(note, " | results that differ from the plain loop's: par simd ", lanes_differ,
           ", gpu ", gpu_differ);
    print(note);
}

fn bodies_row(n: i64, pipe: gfx::ComputePipeline) {
    var ps:   float4[>..] = [];
    var acc:  float4[>..] = [];
    var want: float4[>..] = [];
    for i in n {
        ps.push(float4 { ((i * 7919) % 10007) / 100.0, ((i * 104729) % 10009) / 100.0,
                         ((i * 1299709) % 10037) / 100.0, 1.0 + (i % 7) });
    }
    acc.resize(n, float4_0);
    want.resize(n, float4_0);
    let rounds = clamp(4000000000 / (n * n), 3, 50);
    var t = clock();
    var t_plain = -1.0;
    // The plain loop over 65536 bodies would take most of a minute.
    if n <= 16384 {
        bodies_plain(ps, want);
        t_plain = clock() - t;
    }
    var t_par = 1.0e9;
    for round in rounds {
        t = clock();
        bodies_par(ps, acc);
        t_par = min(t_par, clock() - t);
    }
    if t_plain < 0.0 {
        for i in n { want[i] = acc[i]; }
    }
    var lanes_differ = 0;
    for i in n {
        if acc[i] != want[i] { lanes_differ++; }
    }
    var raw: u8[>..] = [];
    raw.resize(n * 16, 0);
    let g = time_gpu(pipe, bytes_of(ps), raw, n, 0, EPS, max(rounds, 10));
    var got: float4[>..] = [];
    gfx::append_as(raw, got);
    var gpu_differ = 0;
    var worst: f64 = 0.0;
    for i in n {
        if got[i] != want[i] { gpu_differ++; }
        let scale = abs(want[i].x) + abs(want[i].y) + abs(want[i].z);
        let off = abs(got[i].x - want[i].x) + abs(got[i].y - want[i].y) + abs(got[i].z - want[i].z);
        if scale > 0.0 { worst = max(worst, off / scale); }
    }
    var note: u8[>..] = [];
    format(note, "bodies ", n, ": for ");
    if t_plain < 0.0 { format(note, "-"); } else { ms(note, t_plain); }
    format(note, ", par simd ");
    ms(note, t_par);
    gpu_columns(note, g);
    format(note, " | results that differ from ",
           if t_plain < 0.0 { "par simd's" } else { "the plain loop's" }, ": par simd ",
           lanes_differ, ", gpu ", gpu_differ, ", the gpu's worst off by ");
    format_flt(note, worst * 1.0e6, 2);
    format(note, " millionths");
    print(note);
}

fn main() {
    var t = clock();
    guard gfx::open_headless(16, 16) else {
        print("gfx: ", gfx::error());
        return;
    }
    let opened = clock() - t;
    t = clock();
    let map_pipe = gfx::compute_pipeline(map_cs);
    let first = clock() - t;
    t = clock();
    let again = gfx::compute_pipeline(map_cs);
    let second = clock() - t;
    gfx::release(again);
    t = clock();
    let bodies_pipe = gfx::compute_pipeline(bodies_cs);
    let other = clock() - t;
    // The first dispatch of a pipeline apart, in case a backend compiles late.
    let one: f32[64] = [0.5; 64];
    let a = gfx::buffer(gfx::BUFFER_COMPUTE_READ, bytes_of(one));
    let b = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 64 * 4, "");
    t = clock();
    run_gpu(map_pipe, a, b, 64, 1, R);
    gfx::flush();
    let warm = clock() - t;
    var least = 1.0e9;
    for round in 200 {
        t = clock();
        run_gpu(map_pipe, a, b, 64, 1, R);
        gfx::flush();
        least = min(least, clock() - t);
    }
    var note: u8[>..] = [];
    format(note, gfx::driver(), ": open ");
    ms(note, opened);
    format(note, " ms, first pipeline ");
    ms(note, first);
    format(note, " ms, the same again ");
    ms(note, second);
    format(note, " ms, another ");
    ms(note, other);
    format(note, " ms, first dispatch ");
    ms(note, warm);
    format(note, " ms, a dispatch of one group ");
    ms(note, least);
    format(note, " ms; ", hardware_threads(), " hardware threads");
    print(note);
    for steps in [1, 16, 256] {
        for shift in [10, 14, 16, 18, 20, 22, 24, 26] {
            // The largest row is too much work at many steps to wait for.
            if steps == 256 && shift > 24 { continue; }
            map_row(1 << shift, steps, map_pipe);
        }
    }
    for n in [1024, 4096, 16384, 65536] { bodies_row(n, bodies_pipe); }
    gfx::close();
}
