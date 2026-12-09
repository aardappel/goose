// Storage images in 3D, and the one- and two-byte formats r8 and rg8, with
// the gfx module, headless: an R8 3D texture written by a compute shader,
// read back byte for byte, and sampled between its voxels through a linear
// sampler3D; an R32F 3D texture written, updated in place and read through
// a readonly image3D; and R8 and RG8 2D textures written, read back and read
// through readonly images.
import std;
import vec;
import os;
import math;
import gfx;

fn open_or_skip() -> bool {
    if gfx::open_headless(16, 16) { return true; }
    write_stderr(str("gfx: ", gfx::error(), "\n"));
    return false;
}

fn main() {
    guard open_or_skip() else { return; }

    // An 8 x 4 x 2 volume of bytes, voxel (x, y, z) holding 4x + 32y + 128z,
    // and its size as the shader sees it.
    let fill = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 4, local_size_z = 2) in;
        layout(set = 1, binding = 0, r8) uniform writeonly image3D vol;
        layout(std430, set = 1, binding = 1) buffer Size { ivec4 size[]; };
        void main() {
            ivec3 p = ivec3(gl_GlobalInvocationID);
            imageStore(vol, p, vec4(float(4 * p.x + 32 * p.y + 128 * p.z) / 255.0, 0.0, 0.0, 1.0));
            if (all(equal(p, ivec3(0)))) size[0] = ivec4(imageSize(vol), 0);
        }
        """);
    let vol = gfx::texture3d(8, 4, 2, gfx::R8, gfx::COMPUTE_WRITE | gfx::SAMPLED);
    let size = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 16, "");
    let size_out: gfx::Buffer[1] = [size];
    let vol_out: gfx::Texture[1] = [vol];
    gfx::begin_compute(size_out, vol_out);
    gfx::bind(gfx::compute_pipeline(fill));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var bytes: u8[>..] = [];
    gfx::read_texture(vol, bytes);
    var right = 0;
    for z in 2 {
        for y in 4 {
            for x in 8 {
                if bytes[x + 8 * y + 32 * z] == 4 * x + 32 * y + 128 * z { right++; }
            }
        }
    }
    var dims: i32[>..] = [];
    gfx::read_buffer(size, dims, 3);
    print("r8 volume: ", right, " of ", bytes.len, " voxels right, imageSize ", dims);

    // The volume sampled through a linear sampler at points given in voxels,
    // 0 being the first voxel's center: at a voxel center, and between two,
    // four and eight voxels with even and uneven weights. The trilinear blend
    // of the volume's linear pattern is the pattern at the point.
    let tap = embed_shader("comp", """
        layout(local_size_x = 1) in;
        layout(set = 0, binding = 0) uniform sampler3D vol;
        layout(std430, set = 0, binding = 1) readonly buffer Points { vec4 points[]; };
        layout(std430, set = 1, binding = 0) buffer Taps { float taps[]; };
        void main() {
            uint i = gl_GlobalInvocationID.x;
            vec3 uvw = (points[i].xyz + 0.5) / vec3(textureSize(vol, 0));
            taps[i] = textureLod(vol, uvw, 0.0).r * 255.0;
        }
        """);
    let points: float4[6] = [float4 { 0.0, 0.0, 0.0, 0.0 }, float4 { 0.5, 0.0, 0.0, 0.0 },
                             float4 { 2.5, 1.5, 0.0, 0.0 }, float4 { 2.5, 1.5, 0.5, 0.0 },
                             float4 { 6.25, 0.75, 0.5, 0.0 }, float4 { 3.0, 2.5, 0.25, 0.0 }];
    let linear = gfx::sampler(gfx::LINEAR, gfx::CLAMP);
    let at = gfx::buffer(gfx::BUFFER_COMPUTE_READ, bytes_of(points));
    let taps = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 6 * 4, "");
    let taps_out: gfx::Buffer[1] = [taps];
    gfx::begin_compute(taps_out);
    gfx::bind(gfx::compute_pipeline(tap));
    gfx::bind_texture(gfx::COMPUTE, 0, vol, linear);
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, at);
    gfx::dispatch(6, 1, 1);
    gfx::end_compute();
    var got: f32[>..] = [];
    gfx::read_buffer(taps, got, 6);
    var close = true;
    var rounded: i64[>..] = [];
    for i in 6 {
        let want = 4.0 * points[i].x + 32.0 * points[i].y + 128.0 * points[i].z;
        close = close && abs(got[i] - want) < 0.05;
        rounded.push(round(got[i]) as i64);
    }
    print("r8 volume sampled: ", rounded, ", each within 0.05 of a byte of the pattern ", close);

    // A 4 x 4 x 4 R32F volume: written, then doubled plus imageLoad's alpha,
    // which is 1 for a one-component format, in place, then read through a
    // readonly image3D, all four components.
    let write_field = embed_shader("comp", """
        layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;
        layout(set = 1, binding = 0, r32f) uniform writeonly image3D field;
        void main() {
            ivec3 p = ivec3(gl_GlobalInvocationID);
            imageStore(field, p, vec4(float(p.x + 10 * p.y + 100 * p.z) + 0.5));
        }
        """);
    let update_field = embed_shader("comp", """
        layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;
        layout(set = 1, binding = 0, r32f) uniform image3D field;
        void main() {
            ivec3 p = ivec3(gl_GlobalInvocationID);
            vec4 v = imageLoad(field, p);
            imageStore(field, p, vec4(v.x * 2.0 + v.w));
        }
        """);
    let read_field = embed_shader("comp", """
        layout(local_size_x = 4, local_size_y = 4, local_size_z = 4) in;
        layout(set = 0, binding = 0, r32f) uniform readonly image3D field;
        layout(std430, set = 1, binding = 0) buffer Texels { vec4 texels[]; };
        void main() {
            ivec3 p = ivec3(gl_GlobalInvocationID);
            ivec3 n = imageSize(field);
            texels[p.x + n.x * (p.y + n.y * p.z)] = imageLoad(field, p);
        }
        """);
    let field = gfx::texture3d(4, 4, 4, gfx::R32F, gfx::COMPUTE_READ_WRITE | gfx::COMPUTE_READ);
    let no_buffers: gfx::Buffer[>..] = [];
    let field_out: gfx::Texture[1] = [field];
    gfx::begin_compute(no_buffers, field_out);
    gfx::bind(gfx::compute_pipeline(write_field));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    gfx::begin_compute(no_buffers, field_out);
    gfx::bind(gfx::compute_pipeline(update_field));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var values: f32[>..] = [];
    gfx::read_texture(field, values);
    let texels = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 64 * 16, "");
    let texels_out: gfx::Buffer[1] = [texels];
    gfx::begin_compute(texels_out);
    gfx::bind(gfx::compute_pipeline(read_field));
    gfx::bind_storage_texture(gfx::COMPUTE, 0, field);
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var loaded: float4[>..] = [];
    gfx::read_buffer(texels, loaded, 64);
    var updated = 0;
    var whole = 0;
    for i in 64 {
        let want = 2.0 * ((i % 4) + 10 * ((i / 4) % 4) + 100 * (i / 16)) + 2.0;
        if values[i] == want { updated++; }
        let t = loaded[i];
        if t.x == want && t.y == 0.0 && t.z == 0.0 && t.w == 1.0 { whole++; }
    }
    print("r32f volume: ", updated, " of ", values.len, " texels updated in place, ", whole,
          " loaded through a readonly image3D as (v, 0, 0, 1), last ", values[63]);

    // 8 x 8 R8 and RG8 images: written, read back, and read through readonly
    // images, which fill the components they lack with 0 and alpha with 1.
    let write_flat = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 1, binding = 0, r8) uniform writeonly image2D mask;
        layout(set = 1, binding = 1, rg8) uniform writeonly image2D pair;
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            imageStore(mask, p, vec4(float(16 * p.x + p.y) / 255.0));
            imageStore(pair, p, vec4(float(p.x) / 255.0, float(2 * p.y) / 255.0, 0.5, 0.5));
        }
        """);
    let read_flat = embed_shader("comp", """
        layout(local_size_x = 8, local_size_y = 8) in;
        layout(set = 0, binding = 0, r8) uniform readonly image2D mask;
        layout(set = 0, binding = 1, rg8) uniform readonly image2D pair;
        layout(std430, set = 1, binding = 0) buffer Texels { vec4 texels[]; };
        void main() {
            ivec2 p = ivec2(gl_GlobalInvocationID.xy);
            int i = p.x + imageSize(mask).x * p.y;
            texels[2 * i] = round(imageLoad(mask, p) * 255.0);
            texels[2 * i + 1] = round(imageLoad(pair, p) * 255.0);
        }
        """);
    let mask = gfx::texture2d(8, 8, gfx::R8, gfx::COMPUTE_WRITE | gfx::COMPUTE_READ);
    let pair = gfx::texture2d(8, 8, gfx::RG8, gfx::COMPUTE_WRITE | gfx::COMPUTE_READ);
    let flat_out: gfx::Texture[2] = [mask, pair];
    gfx::begin_compute(no_buffers, flat_out);
    gfx::bind(gfx::compute_pipeline(write_flat));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var mask_bytes: u8[>..] = [];
    var pair_bytes: u8[>..] = [];
    gfx::read_texture(mask, mask_bytes);
    gfx::read_texture(pair, pair_bytes);
    let flat_texels = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 128 * 16, "");
    let flat_texels_out: gfx::Buffer[1] = [flat_texels];
    gfx::begin_compute(flat_texels_out);
    gfx::bind(gfx::compute_pipeline(read_flat));
    gfx::bind_storage_texture(gfx::COMPUTE, 0, mask);
    gfx::bind_storage_texture(gfx::COMPUTE, 1, pair);
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    var flat_loaded: float4[>..] = [];
    gfx::read_buffer(flat_texels, flat_loaded, 128);
    var back = 0;
    var through = 0;
    for y in 8 {
        for x in 8 {
            let i = x + 8 * y;
            let m = 16 * x + y;
            if mask_bytes[i] == m && pair_bytes[2 * i] == x &&
               pair_bytes[2 * i + 1] == 2 * y { back++; }
            let a = flat_loaded[2 * i];
            let b = flat_loaded[2 * i + 1];
            if a.x == m && a.y == 0.0 && a.z == 0.0 && a.w == 255.0 && b.x == x &&
               b.y == 2 * y && b.z == 0.0 && b.w == 255.0 { through++; }
        }
    }
    print("r8 and rg8 images: ", back, " of 64 texels read back as written, ", through,
          " loaded as (r, 0, 0, 1) and (r, g, 0, 1)");
    gfx::close();
}
