// An indirect dispatch reading its group counts from a buffer its own compute
// pass writes: nothing orders the pass's writes before the read, so the gfx
// layer reports it and skips it, and the next frame() aborts the program.
import std;
import os;
import gfx;

fn main() {
    guard gfx::open_headless(16, 16) else {
        write_stderr(str("gfx: ", gfx::error(), "\n"));
        return;
    }
    let cs = embed_shader("comp", """
        layout(local_size_x = 1) in;
        layout(std430, set = 1, binding = 0) buffer Args { uint args[]; };
        void main() { args[0] = 1u; args[1] = 1u; args[2] = 1u; }
        """);
    let args = gfx::buffer(gfx::BUFFER_INDIRECT | gfx::BUFFER_COMPUTE_WRITE, 12, "");
    let rw: gfx::Buffer[1] = [args];
    print("dispatching with counts the same pass writes");
    gfx::begin_compute(rw);
    gfx::bind(gfx::compute_pipeline(cs));
    gfx::dispatch_indirect(args, 0);
    gfx::end_compute();
    gfx::frame();
    print("not reached");
}
