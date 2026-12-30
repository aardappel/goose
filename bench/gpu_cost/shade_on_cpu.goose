// The world shaders of samples/30_mini_minecraft.goose written as Goose
// functions, to see how a shader reads in Goose and what the language lacks
// for it (docs/design/gpu.md). They are ordinary functions: nothing compiles
// them for a GPU. The fragment function is run here over a flat wall, one
// fragment per pixel, on the CPU's threads and lanes.
//
// Build and run (from this directory):
//   goose build shade_on_cpu.goose && ./shade_on_cpu
import std;
import math;
import vec;
import os;

let MAX_LAMPS = 16;

struct mat4 { c0: float4, c1: float4, c2: float4, c3: float4 }
fn mul(m: mat4, v: float4) -> float4 { m.c0 * v.x + m.c1 * v.y + m.c2 * v.z + m.c3 * v.w }

struct Vertex { pos: float3, normal: float3, uv: float2, shade: f32, material: f32 }

// eye.w is time; target.w is mining progress, or -1 if nothing is targeted.
struct Scene {
    view_proj: mat4,
    eye:       float4,
    target:    float4,
    lights:    float4[MAX_LAMPS],
    haze:      float4,
    sun:       float4,
}

// What the vertex stage hands the fragment stage.
struct Surface { clip: float4, world: float3, normal: float3, uv: float2, shade: f32, material: f32 }

// A stand-in for a texture and its sampler: the nearest texel, repeating.
struct Texture2D { texels: const float4[:], width: i32, height: i32 }
fn sample(t: Texture2D, uv: float2) -> float4 {
    let x = clamp((fract(uv.x) * t.width) as i32, 0, t.width - 1);
    let y = clamp((fract(uv.y) * t.height) as i32, 0, t.height - 1);
    t.texels[y * t.width + x]
}

// What GLSL has for vectors and `vec` does not.
fn splat(x: f32) -> float3 { float3 { x, x, x } }
fn zxy(v: float3) -> float3 { float3 { v.z, v.x, v.y } }
fn floor(v: float3) -> float3 { float3 { floor(v.x), floor(v.y), floor(v.z) } }
fn fract(v: float3) -> float3 { float3 { fract(v.x), fract(v.y), fract(v.z) } }
fn abs(v: float3) -> float3 { float3 { abs(v.x), abs(v.y), abs(v.z) } }
fn sin(v: float3) -> float3 { float3 { sin(v.x), sin(v.y), sin(v.z) } }
fn min(a: float3, b: float3) -> float3 { float3 { min(a.x, b.x), min(a.y, b.y), min(a.z, b.z) } }
fn max(a: float3, b: float3) -> float3 { float3 { max(a.x, b.x), max(a.y, b.y), max(a.z, b.z) } }

fn world_vertex(v: Vertex, scene: Scene) -> Surface {
    Surface { clip: mul(scene.view_proj, float4 { v.pos.x, v.pos.y, v.pos.z, 1.0 }), world: v.pos,
              normal: v.normal, uv: v.uv, shade: v.shade, material: v.material }
}

fn world_fragment(s: Surface, scene: Scene, atlas: Texture2D) -> float4 {
    let sun = scene.sun;
    var base = xyz(sample(atlas, s.uv));
    let direct = max(dot(s.normal, xyz(sun)), 0.0) * sun.w;
    var light = lerp(float3 { 0.10, 0.14, 0.23 }, float3 { 0.64, 0.73, 0.82 } * 0.48, sun.w);
    light = light + float3 { 0.66, 0.59, 0.43 } * direct;
    light = light * s.shade;
    for l in scene.lights {
        let glow = max(0.0, 1.0 - distance(xyz(l), s.world) / 7.0);
        light = light + float3 { 1.0, 0.63, 0.25 } * (glow * glow * l.w);
    }
    if s.material == 12.0 { light = max(light, float3 { 1.1, 0.96, 0.7 }); }
    if s.material == 10.0 {
        let time = scene.eye.w;
        let wave = sin(s.world.x * 2.7 + time) * sin(s.world.z * 3.1 - time);
        base = base + float3 { 0.04, 0.07, 0.08 } * wave;
        // A literal beside an f32 leaves the call between lerp's f32 and f64
        // forms, so the two ends are named.
        let night: f32 = 0.15;
        let day:   f32 = 0.72;
        light = max(light, splat(lerp(night, day, sun.w)));
    }
    var color = base * light;
    let cell = floor(s.world - s.normal * 0.002);
    let off = abs(cell - xyz(scene.target));
    let targeted = off.x < 0.1 && off.y < 0.1 && off.z < 0.1;
    if s.material >= 0.0 && scene.target.w >= 0.0 && targeted {
        let local = fract(s.world);
        let edge = min(local, splat(1.0) - local) + abs(s.normal);
        if min(edge.x, min(edge.y, edge.z)) < 0.018 { color = float3 { 1.0, 0.91, 0.57 }; }
        // A progressively denser cracked pattern while holding mine.
        let crack = abs(fract(s.world * 5.0 + sin(zxy(s.world) * 13.0) * 0.2) - splat(0.5));
        if scene.target.w > 0.0 && min(crack.x + crack.y, crack.y + crack.z) < scene.target.w * 0.18 {
            color = color * 0.28;
        }
    }
    let far = distance(xyz(scene.eye), s.world);
    let fog_from: f32 = 34.0;
    let fog_to:   f32 = 83.0;
    var fog = smoothstep(fog_from, fog_to, far);
    if scene.haze.w > 0.0 { fog = 1.0 - exp(-far * 0.17); }
    let c = lerp(color, xyz(scene.haze), fog);
    float4 { c.x, c.y, c.z, 1.0 }
}

// A wall of water at z = 3 facing the eye, 20 pixels to the block. The image
// is `distinct` because the atlas holds a slice of the same element type.
fn shade(out: distinct float4[:], w: i64, h: i64, scene: Scene, atlas: Texture2D) {
    assert(out.len == w * h);
    par for y in h {
        let row = out.chunk(y, h);
        simd for x in w {
            let at = Vertex { pos: float3 { x * 0.05, y * 0.05, 3.0 }, normal: float3 { 0.0, 0.0, -1.0 },
                              uv: float2 { x * 0.05, y * 0.05 }, shade: 1.0, material: 10.0 };
            row[x] = world_fragment(world_vertex(at, scene), scene, atlas);
        }
    }
}

fn main() {
    var texels: float4[>..] = [];
    for i in 64 * 64 { texels.push(float4 { (i % 64) / 64.0, (i / 64) / 64.0, 0.5, 1.0 }); }
    let atlas = Texture2D { texels, 64, 64 };
    let none = float4 { 0.0, 0.0, 0.0, 0.0 };
    let scene = Scene { view_proj: mat4 { none, none, none, none }, eye: float4 { 0.0, 0.0, 0.0, 1.5 },
                        target: float4 { 3.0, 2.0, 3.0, 0.5 },
                        lights: [float4 { 5.0, 5.0, 2.0, 1.0 }; MAX_LAMPS],
                        haze: float4 { 0.5, 0.6, 0.7, 0.0 }, sun: float4 { 0.3, 0.8, -0.5, 1.0 } };
    let w = 1920;
    let h = 1080;
    var out: float4[>..] = [];
    out.resize(w * h, none);
    var best = 1.0e9;
    for round in 20 {
        let t = clock();
        shade(out, w, h, scene, atlas);
        best = min(best, clock() - t);
    }
    var sum: f64 = 0.0;
    for p in out { sum += p.x + p.y + p.z; }
    var note: u8[>..] = [];
    format(note, w, " x ", h, " fragments in ");
    format_flt(note, best * 1000.0, 2);
    format(note, " ms, their colors adding up to ");
    format_flt(note, sum, 1);
    print(note);
}
