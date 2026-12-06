// Read backs collected later, headless: one is not ready until its frame has
// gone to the GPU, and is once the GPU has done it; a counter a compute
// shader bumps each frame is read back every frame and collected when
// ready, every value arriving in order; collecting one not
// yet ready waits for it; a texture region read back later matches one read
// at once; and one released uncollected costs nothing.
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
    let bump = embed_shader("comp", """
        layout(local_size_x = 1) in;
        layout(std430, set = 1, binding = 0) buffer Counter { uint n[]; };
        void main() { n[0] += 1u; }
        """);
    let pipeline = gfx::compute_pipeline(bump);
    let counter = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 16, "");
    let rw: gfx::Buffer[1] = [counter];

    // Not ready while its copy is only recorded; ready once flush() has
    // waited for the GPU.
    let first = gfx::read_buffer_later(counter, 0, 4);
    print("ready when made: ", gfx::readback_ready(first), ", size ", gfx::readback_size(first));
    gfx::flush();
    print("ready after flush: ", gfx::readback_ready(first));
    var zero: u32[>..] = [];
    gfx::collect(first, zero);
    print("collected ", zero);

    // 20 frames, each bumping the counter and reading it back, collecting
    // whatever is ready at the top of a frame, in the order made.
    var pending: gfx::Readback[>..] = [];
    var next = 0;
    var seen: u32[>..] = [];
    var frame = 0;
    while gfx::frame() && frame < 20 {
        while next < pending.len && gfx::readback_ready(pending[next]) {
            gfx::collect(pending[next], seen);
            next++;
        }
        gfx::begin_compute(rw);
        gfx::bind(pipeline);
        gfx::dispatch(1, 1, 1);
        gfx::end_compute();
        pending.push(gfx::read_buffer_later(counter, 0, 4));
        frame++;
    }
    // The rest, waiting for each. How many came without waiting depends on
    // how far the GPU is behind, so it isn't printed.
    for i in next..pending.len { gfx::collect(pending[i], seen); }
    var in_order = seen.len == 20;
    for i in seen.len { in_order = in_order && seen[i] == i + 1; }
    print("20 frames read back, all in order: ", in_order);

    // A texture region, read back later and at once.
    let tex = gfx::texture2d(8, 8, gfx::RGBA8, gfx::SAMPLED);
    var pixels: u8[>..] = [];
    for i in 8 * 8 * 4 { pixels.push((i * 7 % 256) as u8); }
    gfx::update_texture(tex, pixels);
    let region = gfx::Region { x: 2, y: 3, w: 4, h: 2 };
    let later = gfx::read_texture_later(tex, region);
    var now: u8[>..] = [];
    now.resize(4 * 2 * 4, 0);
    gfx::read_texture(tex, region, now);
    var got: u8[>..] = [];
    gfx::collect(later, got);
    print("texture region later: ", got.len, " bytes, same as at once ", got == now);

    // Released without collecting, ready or not.
    let dropped = gfx::read_buffer_later(counter, 0, 16);
    gfx::release(dropped);
    let unsent = gfx::read_buffer_later(counter, 4, 4);
    gfx::frame();
    gfx::release(unsent);
    print("released uncollected");
    gfx::close();
}
