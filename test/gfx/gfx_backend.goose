// The backend chosen in code: each of VULKAN, D3D12 and METAL either makes
// its device, which then reports that backend, or fails the open with an
// error naming it, rather than falling back to another. SDL's own choice is
// one of them, so naming it opens too. SDL_GPU_DRIVER in the environment
// overrides the program's choice, so with it set every open reports that.
import std;
import os;
import gfx;

fn main() {
    guard gfx::open_headless(16, 16) else {
        write_stderr(str("gfx: ", gfx::error(), "\n"));
        return;
    }
    let default_driver = gfx::driver();
    gfx::close();
    var forced: u8[>..] = [];
    let env_set = env("SDL_GPU_DRIVER", forced) && forced.len > 0;
    let flags: i32[3] = [gfx::VULKAN, gfx::D3D12, gfx::METAL];
    let names = ["vulkan", "direct3d12", "metal"];
    var default_named = false;
    var all_as_asked = true;
    for i in 3 {
        if gfx::open_headless(16, 16, flags[i]) {
            let driver = gfx::driver();
            all_as_asked = all_as_asked && (if env_set { driver == forced } else { driver == names[i] });
            default_named = default_named || names[i] == default_driver;
            gfx::close();
        } else {
            all_as_asked = all_as_asked && find(gfx::error(), str("no GPU device on ", names[i])) == 0;
        }
    }
    print("SDL's own choice opens when named: ", default_named);
    print("each backend named opens on itself or fails saying so: ", all_as_asked);
}
