// Compute shaders writing one mip of one layer of a texture, headless: a mip
// other than 0 of a 2D texture, two faces of a cube in one pass, and a mip of
// one layer of an array, each read back to see that it alone changed.
import std;
import vec;
import os;
import gfx;

struct Fill { value: float4 }

fn open_or_skip() -> bool {
    if gfx::open_headless(16, 16) { return true; }
    write_stderr(str("gfx: ", gfx::error(), "\n"));
    return false;
}

// Zeros over a region of `bytes` bytes: a new texture's contents are
// undefined.
fn clear(t: gfx::Texture, region: gfx::Region, bytes: i64) {
    var zeros: u8[>..] = [];
    zeros.resize(bytes, 0);
    gfx::update_texture(t, region, zeros);
}

// Whether every float of the region of `t` is `want`.
fn all_are(t: gfx::Texture, region: gfx::Region, floats: i64, want: f32) -> bool {
    var raw: u8[>..] = [];
    raw.resize(floats * 4, 0);
    gfx::read_texture(t, region, raw);
    var fs: f32[>..] = [];
    gfx::append_as(raw, fs);
    var same = true;
    for f in fs { same = same && f == want; }
    same
}

fn main() {
    guard open_or_skip() else { return; }

    // Writes `value` over the whole of one image; and the same into two.
    let fill = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 1, binding = 0, rgba8) uniform writeonly image2D img;
        layout(set = 2, binding = 0) uniform Fill { vec4 value; };
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            if (all(lessThan(p, imageSize(img)))) imageStore(img, p, value);
        }
        """);
    let fill_two = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 1, binding = 0, r32f) uniform writeonly image2D a;
        layout(set = 1, binding = 1, r32f) uniform writeonly image2D b;
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            imageStore(a, p, vec4(3.0));
            imageStore(b, p, vec4(5.0));
        }
        """);
    let fill_float = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 1, binding = 0, r32f) uniform writeonly image2D img;
        layout(set = 2, binding = 0) uniform Fill { vec4 value; };
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            if (all(lessThan(p, imageSize(img)))) imageStore(img, p, value);
        }
        """);
    let none: gfx::Buffer[>..] = [];

    // Mip 2, 4 x 4, of a 16 x 16 RGBA8 texture with its full chain.
    let mipped = gfx::texture(gfx::TextureDesc { width: 16, height: 16, mips: 0,
                                                 usage: gfx::COMPUTE_WRITE | gfx::SAMPLED });
    clear(mipped, gfx::Region {}, 16 * 16 * 4);
    let mip2: gfx::TextureView[1] = [gfx::TextureView { texture: mipped, mip: 2 }];
    gfx::begin_compute(none, mip2);
    gfx::bind(gfx::compute_pipeline(fill));
    gfx::uniforms(gfx::COMPUTE, 0, Fill { value: float4 { 1.0, 0.0, 0.0, 1.0 } });
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var texels: u8[>..] = [];
    texels.resize(4 * 4 * 4, 0);
    gfx::read_texture(mipped, gfx::Region { mip: 2 }, texels);
    var red = 0;
    for i in 16 { if texels[i * 4] == 255 && texels[i * 4 + 3] == 255 { red++; } }
    let mip0 = gfx::read_pixels(mipped);
    var untouched = true;
    for b in mip0 { untouched = untouched && b == 0; }
    print("mip 2: ", red, " of 16 texels red; mip 0 untouched ", untouched);

    // Faces 3 and 5 of an 8 x 8 R32F cube, in one pass.
    let cube = gfx::texture_cube(8, gfx::R32F, gfx::COMPUTE_WRITE | gfx::SAMPLED);
    for f in 6 { clear(cube, gfx::Region { layer: f as i32 }, 8 * 8 * 4); }
    let faces: gfx::TextureView[2] = [gfx::TextureView { texture: cube, layer: 3 },
                                      gfx::TextureView { texture: cube, layer: 5 }];
    gfx::begin_compute(none, faces);
    gfx::bind(gfx::compute_pipeline(fill_two));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var face_values: f32[>..] = [];
    for f in 6 {
        var raw: u8[>..] = [];
        raw.resize(8 * 8 * 4, 0);
        gfx::read_texture(cube, gfx::Region { layer: f as i32 }, raw);
        var fs: f32[>..] = [];
        gfx::append_as(raw, fs);
        var same = true;
        for v in fs { same = same && v == fs[0]; }
        face_values.push(if same { fs[0] } else { -1.0 });
    }
    print("cube faces: ", face_values);

    // Mip 1 of layer 2 of a 4-layer 8 x 8 R32F array with 2 mips.
    let array = gfx::texture(gfx::TextureDesc { kind: gfx::TEXTURE_2D_ARRAY, format: gfx::R32F,
                                                usage: gfx::COMPUTE_WRITE | gfx::SAMPLED,
                                                width: 8, height: 8, depth: 4, mips: 2 });
    for l in 1..3 {
        clear(array, gfx::Region { layer: l as i32 }, 8 * 8 * 4);
        clear(array, gfx::Region { mip: 1, layer: l as i32 }, 4 * 4 * 4);
    }
    let layer2: gfx::TextureView[1] = [gfx::TextureView { texture: array, mip: 1, layer: 2 }];
    gfx::begin_compute(none, layer2);
    gfx::bind(gfx::compute_pipeline(fill_float));
    gfx::uniforms(gfx::COMPUTE, 0, Fill { value: float4 { 7.0, 0.0, 0.0, 0.0 } });
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    print("array: mip 1 of layer 2 written ",
          all_are(array, gfx::Region { mip: 1, layer: 2 }, 16, 7.0),
          ", of layer 1 untouched ", all_are(array, gfx::Region { mip: 1, layer: 1 }, 16, 0.0),
          ", mip 0 of layer 2 untouched ", all_are(array, gfx::Region { layer: 2 }, 64, 0.0));
    gfx::close();
}
