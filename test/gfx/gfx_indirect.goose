// Indirect dispatches and draws, headless: a compute pass picks items into a
// list it counts with an atomic, a second writes the group count for that
// list into an indirect buffer, and a third runs as many groups as that says,
// with no read back to size it. Then draws whose counts come from a buffer:
// written by a compute shader, and indexed ones written by the program, each
// a list of records some of which draw nothing.
import std;
import vec;
import os;
import gfx;

struct Vertex { pos: float2, color: float4 }

fn open_or_skip() -> bool {
    if gfx::open_headless(16, 16) { return true; }
    write_stderr(str("gfx: ", gfx::error(), "\n"));
    return false;
}

// The 16 x 16 target's red and green pixels, counted: which quads drew.
fn count_colors(t: gfx::Texture) -> u8[>..] {
    let px = gfx::read_pixels(t);
    var red = 0;
    var green = 0;
    for i in 256 {
        if px[i * 4] == 255 { red++; }
        if px[i * 4 + 1] == 255 { green++; }
    }
    str(red, " red, ", green, " green")
}

fn main() {
    guard open_or_skip() else { return; }

    // Of 1000 values, the multiples of 7 go into a list, counted.
    let pick = embed_shader("comp", """
        layout(local_size_x = 64) in;
        layout(std430, set = 1, binding = 0) buffer List { uint items[]; };
        layout(std430, set = 1, binding = 1) buffer Count { uint count[]; };
        void main() {
            uint v = gl_GlobalInvocationID.x;
            if (v >= 1000u || v % 7u != 0u) return;
            items[v / 7u] = v;
            atomicAdd(count[0], 1u);
        }
        """);
    // The groups of 64 that cover the list, as a dispatch's group counts.
    let size = embed_shader("comp", """
        layout(local_size_x = 1) in;
        layout(std430, set = 0, binding = 0) readonly buffer Count { uint count[]; };
        layout(std430, set = 1, binding = 0) buffer Args { uint args[]; };
        void main() {
            args[0] = (count[0] + 63u) / 64u;
            args[1] = 1u;
            args[2] = 1u;
        }
        """);
    // Each item of the list doubled, in a group count read from the GPU.
    let double = embed_shader("comp", """
        layout(local_size_x = 64) in;
        layout(std430, set = 0, binding = 0) readonly buffer List { uint items[]; };
        layout(std430, set = 0, binding = 1) readonly buffer Count { uint count[]; };
        layout(std430, set = 1, binding = 0) buffer Out { uint doubled[]; };
        layout(std430, set = 1, binding = 1) buffer Ran { uint groups[]; };
        void main() {
            uint i = gl_GlobalInvocationID.x;
            if (gl_LocalInvocationID.x == 0u) atomicAdd(groups[0], 1u);
            if (i < count[0]) doubled[i] = items[i] * 2u;
        }
        """);
    let list = gfx::buffer(gfx::BUFFER_COMPUTE_READ | gfx::BUFFER_COMPUTE_WRITE, 1024 * 4, "");
    let count = gfx::buffer(gfx::BUFFER_COMPUTE_READ | gfx::BUFFER_COMPUTE_WRITE, 4, "");
    let args = gfx::buffer(gfx::BUFFER_INDIRECT | gfx::BUFFER_COMPUTE_WRITE, 12, "");
    let doubled = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 1024 * 4, "");
    let ran = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 4, "");
    let picking: gfx::Buffer[2] = [list, count];
    gfx::begin_compute(picking);
    gfx::bind(gfx::compute_pipeline(pick));
    gfx::dispatch(16, 1, 1);
    gfx::end_compute();
    let sizing: gfx::Buffer[1] = [args];
    gfx::begin_compute(sizing);
    gfx::bind(gfx::compute_pipeline(size));
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, count);
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    let doubling: gfx::Buffer[2] = [doubled, ran];
    gfx::begin_compute(doubling);
    gfx::bind(gfx::compute_pipeline(double));
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, list);
    gfx::bind_storage_buffer(gfx::COMPUTE, 1, count);
    gfx::dispatch_indirect(args, 0);
    gfx::end_compute();
    var n: u32[>..] = [];
    gfx::read_buffer(count, n, 1);
    var groups: u32[>..] = [];
    gfx::read_buffer(ran, groups, 1);
    var out: u32[>..] = [];
    gfx::read_buffer(doubled, out, n[0]);
    var sum = 0;
    for v in out { sum += v; }
    print("picked ", n[0], ", ran ", groups[0], " groups, doubled sum ", sum);

    // Two quads, the top left and bottom right quarters of the target, red
    // and green, as two triangles each.
    let quads: Vertex[12] = [
        Vertex { pos: float2 { -1.0, 1.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, 1.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, 0.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { -1.0, 1.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, 0.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { -1.0, 0.0 }, color: float4 { 1.0, 0.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, 0.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 1.0, 0.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 1.0, -1.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, 0.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 1.0, -1.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
        Vertex { pos: float2 { 0.0, -1.0 }, color: float4 { 0.0, 1.0, 0.0, 1.0 } },
    ];
    let vs = embed_shader("vert", """
        layout(location = 0) in vec2 a_pos;
        layout(location = 1) in vec4 a_color;
        layout(location = 0) out vec4 v_color;
        void main() {
            v_color = a_color;
            gl_Position = vec4(a_pos, 0.0, 1.0);
        }
        """);
    let fs = embed_shader("frag", """
        layout(location = 0) in vec4 v_color;
        layout(location = 0) out vec4 result;
        void main() { result = v_color; }
        """);
    let vertices = gfx::vertex_buffer(bytes_of(quads));
    let pipeline = gfx::pipeline(vs, fs);
    let black = float4 { 0.0, 0.0, 0.0, 1.0 };

    // Four records written by a compute shader: the second quad, nothing (no
    // instances), the first quad, nothing (no vertices). Its first_vertex
    // picks the quad, as vertex buffer reads count it on every backend.
    let write_draws = embed_shader("comp", """
        layout(local_size_x = 4) in;
        layout(std430, set = 1, binding = 0) buffer Draws { uvec4 draws[]; };
        void main() {
            uint i = gl_LocalInvocationID.x;
            uvec4 quad = uvec4(6u, 1u, i == 0u ? 6u : 0u, 0u);
            draws[i] = i == 1u ? uvec4(6u, 0u, 0u, 0u) : i == 3u ? uvec4(0u, 1u, 0u, 0u) : quad;
        }
        """);
    let draws = gfx::buffer(gfx::BUFFER_INDIRECT | gfx::BUFFER_COMPUTE_WRITE, 4 * 16, "");
    let drawing: gfx::Buffer[1] = [draws];
    gfx::begin_compute(drawing);
    gfx::bind(gfx::compute_pipeline(write_draws));
    gfx::dispatch(1, 1, 1);
    gfx::end_compute();
    let target = gfx::render_target(16, 16, gfx::RGBA8);
    gfx::begin_pass(target, gfx::Texture { 0 }, black);
    gfx::bind(pipeline);
    gfx::bind_vertex_buffer(vertices);
    gfx::draw_indirect(draws, 0, 4);
    gfx::end_pass();
    print("drawn from a compute shader's records: ", count_colors(target));
    // From the third record on: the first quad alone.
    gfx::begin_pass(target, gfx::Texture { 0 }, black);
    gfx::bind(pipeline);
    gfx::bind_vertex_buffer(vertices);
    gfx::draw_indirect(draws, 2 * 16, 2);
    gfx::end_pass();
    print("from the third record on: ", count_colors(target));

    // Indexed, records from the program: one quad's six indices, drawn at
    // a vertex offset of 0 and of 6, and once more with no instances.
    let indices: u16[6] = [0, 1, 2, 3, 4, 5];
    let index = gfx::index_buffer(bytes_of(indices));
    let records: gfx::IndexedDrawCommand[3] = [
        gfx::IndexedDrawCommand { indices: 6, instances: 1, first_index: 0, vertex_offset: 6,
                                  first_instance: 0 },
        gfx::IndexedDrawCommand { indices: 6, instances: 0, first_index: 0, vertex_offset: 0,
                                  first_instance: 0 },
        gfx::IndexedDrawCommand { indices: 6, instances: 1, first_index: 0, vertex_offset: 0,
                                  first_instance: 0 },
    ];
    let indexed = gfx::buffer(gfx::BUFFER_INDIRECT, bytes_of(records));
    gfx::begin_pass(target, gfx::Texture { 0 }, black);
    gfx::bind(pipeline);
    gfx::bind_vertex_buffer(vertices);
    gfx::bind_index_buffer(index, 2);
    gfx::draw_indexed_indirect(indexed, 0, 2);
    gfx::end_pass();
    print("indexed, the first two records: ", count_colors(target));
    gfx::begin_pass(target, gfx::Texture { 0 }, black);
    gfx::bind(pipeline);
    gfx::bind_vertex_buffer(vertices);
    gfx::bind_index_buffer(index, 2);
    gfx::draw_indexed_indirect(indexed, 0, 3);
    gfx::end_pass();
    print("indexed, all three: ", count_colors(target));
    gfx::close();
}
