// Copies between GPU resources, headless: part of one buffer into another,
// after a compute shader wrote it and before one reads the copy, all in
// order with no read back between; a 2D region into another texture at an
// offset; one layer of an array into another layer of the same texture; a
// box of a 3D texture; a whole texture; and a depth texture's whole mip.
import std;
import vec;
import os;
import gfx;

fn open_or_skip() -> bool {
    if gfx::open_headless(16, 16) { return true; }
    write_stderr(str("gfx: ", gfx::error(), "\n"));
    return false;
}

fn main() {
    guard open_or_skip() else { return; }

    // 16 words written as their index plus 100, words 4 to 11 copied to the
    // start of another buffer, and that read by a shader that adds 1000.
    let fill = embed_shader("comp", """
        layout(local_size_x = 16) in;
        layout(std430, set = 1, binding = 0) buffer Out { uint words[]; };
        void main() { words[gl_LocalInvocationID.x] = gl_LocalInvocationID.x + 100u; }
        """);
    let add = embed_shader("comp", """
        layout(local_size_x = 8) in;
        layout(std430, set = 0, binding = 0) readonly buffer In { uint copied[]; };
        layout(std430, set = 1, binding = 0) buffer Out { uint sums[]; };
        void main() { sums[gl_LocalInvocationID.x] = copied[gl_LocalInvocationID.x] + 1000u; }
        """);
    let a = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 64, "");
    let b = gfx::buffer(gfx::BUFFER_COMPUTE_READ, 64, "");
    let c = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 32, "");
    let rw_a: gfx::Buffer[1] = [a];
    gfx::begin_compute(rw_a);
    gfx::bind(gfx::compute_pipeline(fill));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    gfx::copy_buffer(a, 16, b, 0, 32);
    let rw_c: gfx::Buffer[1] = [c];
    gfx::begin_compute(rw_c);
    gfx::bind(gfx::compute_pipeline(add));
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, b);
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var sums: u32[>..] = [];
    gfx::read_buffer(c, sums, 8);
    var rest: u32[>..] = [];
    gfx::read_buffer(b, rest, 16);
    print("buffer copy, then a shader on it: ", sums, ", past the copy ", rest[8..16]);

    // An 8 x 8 RGBA8 texture of distinct bytes; its 3 x 2 block at (1, 2)
    // copied to (4, 5) of a zeroed one.
    var pixels: u8[>..] = [];
    for i in 8 * 8 * 4 { pixels.push((i % 251 + 1) as u8); }
    let src = gfx::texture2d(8, 8, gfx::RGBA8, gfx::SAMPLED);
    gfx::update_texture(src, pixels);
    let dst = gfx::texture2d(8, 8, gfx::RGBA8, gfx::SAMPLED);
    var zeros: u8[>..] = [];
    zeros.resize(8 * 8 * 4, 0);
    gfx::update_texture(dst, zeros);
    gfx::copy_texture(src, gfx::Region { x: 1, y: 2, w: 3, h: 2 }, dst, gfx::Region { x: 4, y: 5 });
    let out = gfx::read_pixels(dst);
    var right = 0;
    var untouched = 0;
    for y in 8 {
        for x in 8 {
            let inside = x >= 4 && x < 7 && y >= 5 && y < 7;
            for k in 4 {
                let got = out[(y * 8 + x) * 4 + k];
                if inside && got == pixels[((y - 3) * 8 + x - 3) * 4 + k] { right++; }
                if !inside && got == 0 { untouched++; }
            }
        }
    }
    print("2D region: ", right, " of 24 bytes copied, ", untouched, " of 232 untouched");

    // Layer 1 of a 3-layer R32F array copied onto its layer 2.
    let array = gfx::texture_array(4, 4, 3, gfx::R32F, gfx::SAMPLED);
    for l in 3 {
        var layer: f32[>..] = [];
        for i in 16 { layer.push(l * 100.0 + i); }
        gfx::update_texture(array, gfx::Region { layer: l as i32 }, bytes_of(layer));
    }
    gfx::copy_texture(array, gfx::Region { layer: 1 }, array, gfx::Region { layer: 2 });
    var layers: f32[>..] = [];
    for l in 3 {
        var raw: u8[>..] = [];
        raw.resize(64, 0);
        gfx::read_texture(array, gfx::Region { layer: l as i32 }, raw);
        var fs: f32[>..] = [];
        gfx::append_as(raw, fs);
        layers.push(fs[5]);
    }
    print("array layer 1 onto layer 2, texel 5 of each layer: ", layers);

    // A 2 x 2 x 2 box of a 4 x 4 x 4 R8 3D texture, from (1, 1, 1) to (0, 0, 2).
    var voxels: u8[>..] = [];
    for i in 64 { voxels.push(i as u8); }
    let vol = gfx::texture3d(4, 4, 4, gfx::R8, gfx::SAMPLED);
    gfx::update_texture(vol, voxels);
    let vol2 = gfx::texture3d(4, 4, 4, gfx::R8, gfx::SAMPLED);
    var none: u8[>..] = [];
    none.resize(64, 0);
    gfx::update_texture(vol2, none);
    gfx::copy_texture(vol, gfx::Region { x: 1, y: 1, z: 1, w: 2, h: 2, d: 2 }, vol2,
                      gfx::Region { z: 2 });
    let got = gfx::read_pixels(vol2);
    var box: u32[>..] = [];
    for z in 2..4 { for y in 2 { for x in 2 { box.push(got[z * 16 + y * 4 + x]); } } }
    print("3D box: ", box);

    // Whole textures: RGBA8, and a depth texture cleared to 0.25 copied into
    // one then sampled as depth.
    let whole = gfx::texture2d(8, 8, gfx::RGBA8, gfx::SAMPLED);
    gfx::copy_texture(src, whole);
    print("whole texture: same ", gfx::read_pixels(whole) == pixels);
    let depth = gfx::texture2d(8, 8, gfx::DEPTH, gfx::DEPTH_TARGET | gfx::SAMPLED);
    let depth2 = gfx::texture2d(8, 8, gfx::DEPTH, gfx::DEPTH_TARGET | gfx::SAMPLED);
    gfx::begin_pass(gfx::PassDesc { depth: depth, depth_value: 0.25 });
    gfx::end_pass();
    gfx::copy_texture(depth, depth2);
    let fullscreen = embed_shader("vert", """
        layout(location = 0) out vec2 v_uv;
        void main() {
            vec2 p = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
            v_uv = p;
            gl_Position = vec4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0);
        }
        """);
    let show_depth = embed_shader("frag", """
        layout(location = 0) in vec2 v_uv;
        layout(location = 0) out vec4 result;
        layout(set = 2, binding = 0) uniform sampler2D depth;
        void main() { result = vec4(texture(depth, v_uv).r); }
        """);
    let shown = gfx::render_target(8, 8, gfx::RGBA8);
    gfx::begin_pass(shown, gfx::Texture { 0 }, float4 { 0.0, 0.0, 0.0, 1.0 });
    gfx::bind(gfx::pipeline(fullscreen, show_depth));
    gfx::bind_texture(gfx::FRAGMENT, 0, depth2, gfx::sampler(gfx::NEAREST, gfx::CLAMP));
    gfx::draw(3);
    gfx::end_pass();
    print("depth copied, sampled as red ", gfx::read_pixels(shown)[0], " of 255");
    gfx::close();
}
