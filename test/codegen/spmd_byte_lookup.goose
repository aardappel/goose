// Any byte index into a fixed 16-byte table can use a shuffle. Where the
// index is not proved in range, only active lanes are checked. Slices
// and the 128-bit baseline keep their ordinary gathers.
import std;

const LUT: u8[16] = [7, 3, 1, 17, 9, 73, 213, 255, 32, 13, 95, 43, 120, 89, 0, 4];

fn lookup(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len { out[i] = LUT[src[i] & 15]; }
}

fn high_nibble(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len { out[i] = LUT[src[i] >> 4]; }
}

struct Tables { bytes: u8[16] }

fn local_and_field(out: distinct u8[:], src: const u8[:], t: const Tables&, first: u8) {
    assert(out.len == src.len);
    var local: u8[16] = LUT;
    local[0] = first;
    simd for i in out.len {
        let k = src[i] >> 4;
        out[i] = local[src[i] % 16] ^ t.bytes[k];
    }
}

fn guarded(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len {
        let x = src[i];
        if x < 16 { out[i] = LUT[x]; }
    }
}

fn masked(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len {
        if src[i] & 128 != 0 { out[i] = LUT[15 & src[i]]; }
    }
}

fn ordinary(out: distinct u8[:], src: const u8[:], table: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len { out[i] = table[src[i] & 15]; }
}

fn unknown(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len { out[i] = LUT[src[i]]; }
}

fn main() {
    var src: u8[259] = [0; 259];
    var dst: u8[259] = [0; 259];
    var t = Tables { LUT };
    t.bytes[15] = 181;
    for i in src.len { src[i] = ((i * 73) % 256) as u8; }
    for n in [0, 1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 255, 256, 259] {
        lookup(dst[..n], src[..n]);
        for i in n { assert(dst[i] == LUT[src[i] & 15]); }
        high_nibble(dst[..n], src[..n]);
        for i in n { assert(dst[i] == LUT[src[i] >> 4]); }
        local_and_field(dst[..n], src[..n], t, 42);
        for i in n {
            let low = src[i] % 16;
            let a = if low == 0 { 42 as u8 } else { LUT[low] };
            assert(dst[i] == (a ^ t.bytes[src[i] >> 4]));
        }
        for i in n { dst[i] = 231; }
        guarded(dst[..n], src[..n]);
        for i in n { assert(dst[i] == (if src[i] < 16 { LUT[src[i]] } else { 231 })); }
        for i in n { dst[i] = 231; }
        masked(dst[..n], src[..n]);
        for i in n { assert(dst[i] == (if src[i] & 128 != 0 { LUT[src[i] & 15] } else { 231 })); }
        ordinary(dst[..n], src[..n], LUT);
        for i in n { assert(dst[i] == LUT[src[i] & 15]); }
    }
    for i in src.len { src[i] &= 15; }
    unknown(dst, src);
    for i in src.len { assert(dst[i] == LUT[src[i]]); }
    print("ok");
}
