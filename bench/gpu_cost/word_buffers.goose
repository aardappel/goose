// Storage buffers as arrays of 32-bit words, which is how a compute shader
// can read a Goose struct at its own packed offsets, with nothing converted
// at the upload (docs/design/gpu.md). Two measurements:
//
// * the n-body kernel of gpu_cost.goose reading its bodies as `vec4`s and as
//   four words each, to see what the words cost;
// * a step over particles of 28 bytes, a layout no std430 struct has, in
//   place on the GPU and by a `par simd for`, to see that the bytes agree.
//
// Build and run (from this directory):
//   goose build word_buffers.goose && ./word_buffers
import std;
import os;
import vec;
import gfx;

let EPS: f32 = 0.01;

struct Params { count: u32, width: u32, unused: u32, k: f32 }

let typed_cs = embed_shader("comp", """
    layout(local_size_x = 64) in;
    layout(std430, set = 0, binding = 0) readonly buffer In { vec4 ps[]; };
    layout(std430, set = 1, binding = 0) buffer Out { vec4 acc[]; };
    layout(set = 2, binding = 0) uniform Params { uint count; uint width; uint unused; float eps; };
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

let words_cs = embed_shader("comp", """
    layout(local_size_x = 64) in;
    layout(std430, set = 0, binding = 0) readonly buffer In { uint ps[]; };
    layout(std430, set = 1, binding = 0) buffer Out { uint acc[]; };
    layout(set = 2, binding = 0) uniform Params { uint count; uint width; uint unused; float eps; };
    void main() {
        uint i = gl_GlobalInvocationID.y * width + gl_GlobalInvocationID.x;
        if (i < count) {
            float px = uintBitsToFloat(ps[i * 4u]);
            float py = uintBitsToFloat(ps[i * 4u + 1u]);
            float pz = uintBitsToFloat(ps[i * 4u + 2u]);
            float sx = 0.0;
            float sy = 0.0;
            float sz = 0.0;
            for (uint j = 0u; j < count; j++) {
                float dx = uintBitsToFloat(ps[j * 4u]) - px;
                float dy = uintBitsToFloat(ps[j * 4u + 1u]) - py;
                float dz = uintBitsToFloat(ps[j * 4u + 2u]) - pz;
                float d2 = dx * dx + dy * dy + dz * dz + eps;
                float f = uintBitsToFloat(ps[j * 4u + 3u]) / (d2 * sqrt(d2));
                sx += dx * f;
                sy += dy * f;
                sz += dz * f;
            }
            acc[i * 4u] = floatBitsToUint(sx);
            acc[i * 4u + 1u] = floatBitsToUint(sy);
            acc[i * 4u + 2u] = floatBitsToUint(sz);
            acc[i * 4u + 3u] = 0u;
        }
    }
    """);

// 28 bytes: the velocity starts at byte 12, where std430 would put it at 16.
struct Particle { p: float3, v: float3, m: f32 }

fn step_cpu(ps: Particle[:], dt: f32) {
    par simd for &q in ps { q.p = q.p + q.v * dt; }
}

// The same step, on seven words per particle.
let step_cs = embed_shader("comp", """
    layout(local_size_x = 64) in;
    layout(std430, set = 1, binding = 0) buffer Ps { uint w[]; };
    layout(set = 2, binding = 0) uniform Params { uint count; uint width; uint unused; float dt; };
    void main() {
        uint i = gl_GlobalInvocationID.y * width + gl_GlobalInvocationID.x;
        if (i < count) {
            uint o = i * 7u;
            w[o] = floatBitsToUint(uintBitsToFloat(w[o]) + uintBitsToFloat(w[o + 3u]) * dt);
            w[o + 1u] = floatBitsToUint(uintBitsToFloat(w[o + 1u]) + uintBitsToFloat(w[o + 4u]) * dt);
            w[o + 2u] = floatBitsToUint(uintBitsToFloat(w[o + 2u]) + uintBitsToFloat(w[o + 5u]) * dt);
        }
    }
    """);

// One dispatch over n elements; a zero `input` binds no read-only buffer.
fn run_gpu(pipe: gfx::ComputePipeline, input: gfx::Buffer, output: gfx::Buffer, n: i64, k: f32) {
    let groups = (n + 63) / 64;
    let gx = min(groups, 16384);
    let gy = (groups + gx - 1) / gx;
    let rw: gfx::Buffer[1] = [output];
    gfx::begin_compute(rw);
    gfx::bind(pipe);
    if input.id != 0 { gfx::bind_storage_buffer(gfx::COMPUTE, 0, input); }
    gfx::uniforms(gfx::COMPUTE, 0, Params { count: n as u32, width: (gx * 64) as u32, unused: 0,
                                            k: k });
    gfx::dispatch(gx, gy, 1);
    gfx::end_compute();
}

fn best_run(pipe: gfx::ComputePipeline, input: gfx::Buffer, output: gfx::Buffer, n: i64,
            k: f32) -> f64 {
    var best = 1.0e9;
    for round in 20 {
        let t = clock();
        run_gpu(pipe, input, output, n, k);
        gfx::flush();
        best = min(best, clock() - t);
    }
    best
}

fn bodies(n: i64, typed: gfx::ComputePipeline, words: gfx::ComputePipeline) {
    var ps: float4[>..] = [];
    for i in n {
        ps.push(float4 { ((i * 7919) % 10007) / 100.0, ((i * 104729) % 10009) / 100.0,
                         ((i * 1299709) % 10037) / 100.0, 1.0 + (i % 7) });
    }
    let input = gfx::buffer(gfx::BUFFER_COMPUTE_READ, bytes_of(ps));
    let acc_typed = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, n * 16, "");
    let acc_words = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, n * 16, "");
    // Each twice, in turn, so that neither is the one the GPU was idle before.
    var t_typed = best_run(typed, input, acc_typed, n, EPS);
    var t_words = best_run(words, input, acc_words, n, EPS);
    t_typed = min(t_typed, best_run(typed, input, acc_typed, n, EPS));
    t_words = min(t_words, best_run(words, input, acc_words, n, EPS));
    var a: u8[>..] = [];
    var b: u8[>..] = [];
    a.resize(n * 16, 0);
    b.resize(n * 16, 0);
    gfx::read_buffer(acc_typed, 0, a);
    gfx::read_buffer(acc_words, 0, b);
    var differ = 0;
    for i in n {
        var same = true;
        for k in 16 { same = same && a[i * 16 + k] == b[i * 16 + k]; }
        if !same { differ++; }
    }
    var note: u8[>..] = [];
    format(note, "bodies ", n, ": as vec4s ");
    format_flt(note, t_typed * 1000.0, 2);
    format(note, " ms, as words ");
    format_flt(note, t_words * 1000.0, 2);
    format(note, " ms, results whose bits differ between the two ", differ);
    print(note);
    gfx::release(input);
    gfx::release(acc_typed);
    gfx::release(acc_words);
}

fn particles(n: i64, step: gfx::ComputePipeline) {
    let dt: f32 = 0.016;
    var ps: Particle[>..] = [];
    for i in n {
        ps.push(Particle { float3 { i * 0.25, i * 0.5, 1.0 + i },
                           float3 { 1.0 + (i % 13) * 0.37, 2.0, -(i % 5) * 1.1 }, 1.0 });
    }
    let buf = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, bytes_of(ps));
    run_gpu(step, gfx::Buffer { 0 }, buf, n, dt);
    var after: u8[>..] = [];
    after.resize(bytes_of(ps).len, 0);
    gfx::read_buffer(buf, 0, after);
    let t_gpu = best_run(step, gfx::Buffer { 0 }, buf, n, dt);
    step_cpu(ps, dt);
    let mine = bytes_of(ps);
    var differ = 0;
    for i in n {
        var same = true;
        for k in 28 { same = same && after[i * 28 + k] == mine[i * 28 + k]; }
        if !same { differ++; }
    }
    var t_cpu = 1.0e9;
    for round in 20 {
        let t = clock();
        step_cpu(ps, dt);
        t_cpu = min(t_cpu, clock() - t);
    }
    var note: u8[>..] = [];
    format(note, "particles of ", mine.len / n, " bytes, ", n, ": a step on the gpu ");
    format_flt(note, t_gpu * 1000.0, 2);
    format(note, " ms, par simd ");
    format_flt(note, t_cpu * 1000.0, 2);
    format(note, " ms, particles whose bytes differ after one step ", differ);
    print(note);
    gfx::release(buf);
}

fn main() {
    guard gfx::open_headless(16, 16) else {
        print("gfx: ", gfx::error());
        return;
    }
    print(gfx::driver());
    let typed = gfx::compute_pipeline(typed_cs);
    let words = gfx::compute_pipeline(words_cs);
    let step = gfx::compute_pipeline(step_cs);
    for n in [16384, 65536] { bodies(n, typed, words); }
    particles(1 << 20, step);
    gfx::close();
}
