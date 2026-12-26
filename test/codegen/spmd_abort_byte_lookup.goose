// Inactive indices are out of range too: the first active bad lane is
// reported before the shuffle, rather than wrapping into the table.
import std;

const LUT: u8[16] = [7; 16];

fn lookup(out: distinct u8[:], src: const u8[:], enabled: const u8[:]) {
    assert(out.len == src.len && out.len == enabled.len);
    simd for i in out.len {
        if enabled[i] != 0 { out[i] = LUT[src[i]]; }
    }
}

fn main() {
    var src: u8[128] = [255; 128];
    var enabled: u8[128] = [0; 128];
    var dst: u8[128] = [42; 128];
    lookup(dst, src, enabled);
    for x in dst { assert(x == 42); }
    print("masked");
    src[13] = 16;
    enabled[13] = 1;
    lookup(dst, src, enabled);
}
