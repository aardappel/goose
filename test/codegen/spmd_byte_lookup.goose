// A 16-byte constant table and masked byte index are a byte shuffle when
// the SIMD version has one. The 128-bit baseline and scalar tail still
// index the table; other tables and unproven indices keep ordinary gathers.
import std;

const LUT: u8[16] = [7, 3, 1, 17, 9, 73, 213, 255, 32, 13, 95, 43, 120, 89, 0, 4];

fn lookup(out: distinct u8[:], src: const u8[:]) {
    assert(out.len == src.len);
    simd for i in out.len { out[i] = LUT[src[i] & 15]; }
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
    for i in src.len { src[i] = (i % 256) as u8; }
    for n in [0, 1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 255, 256, 259] {
        lookup(dst[..n], src[..n]);
        for i in n { assert(dst[i] == LUT[src[i] & 15]); }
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
