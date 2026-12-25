// Gathers in a `simd for` lowered to lanes (docs/design/child_threads.md
// 4.11): an element of an array the body only reads, at an index of each
// lane's own. The bounds check BCE kept is a vector compare under the
// mask, the elements of lanes that are off are not read (an index there
// may be anything, and an empty array has no element at all), and indices
// and elements of every width are covered: an instruction where the
// target has one, lane by lane elsewhere.

import std;
import binary;
import vec;

struct Node { w: f32, next: i32, tag: u8, live: bool }

const PERM: i32[16] = [3, 14, 1, 7, 12, 0, 9, 5, 15, 2, 11, 6, 13, 4, 10, 8];

fn fnv(h: u64, v: u64) -> u64 {
    var x = h;
    for b in 8 { x = (x ^ ((v >> (8 * b)) & 255)) * 1099511628211; }
    return x;
}

fn sum_f32(xs: const f32[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, binary::bits_of_f32(v)); }
    return h;
}

fn sum_i64(xs: const i64[:]) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs { h = fnv(h, v as! u64); }
    return h;
}

fn next(s: u64&) -> u64 {
    s = s * 6364136223846793005 + 1442695040888963407;
    return s >> 17;
}

// A table of floats by an i64 index, clamped, and by an i32 one; a
// permutation looked up three deep.
fn lookup(out: distinct f32[:], xs: const f32[:], table: const f32[:], idx: const i32[:]) {
    assert(out.len == xs.len && idx.len == xs.len && table.len > 0);
    simd for i in out.len {
        let v = xs[i] * (table.len - 1);
        let k = clamp(v as i64, 0, table.len - 1);
        let k1 = min(k + 1, table.len - 1);
        let a = lerp(table[k], table[k1], v - k);
        let j = idx[i];
        let h = PERM[PERM[PERM[j & 15] ^ 5] + 0] & 15;
        out[i] = a + table[j % table.len] * 0.5 + h;
    }
}

// Under masks: the lanes that are off hold indices far outside the array.
fn masked(out: distinct i64[:], keys: const i64[:], vals: const i64[:]) {
    assert(out.len == keys.len);
    simd for i in out.len {
        let k = keys[i];
        var r: i64 = -1;
        if k >= 0 && k < vals.len {
            r = vals[k];
            if r & 1 == 1 && r < vals.len { r += vals[r]; }
        }
        out[i] = r;
    }
}

// Every lane off, over an array with no element.
fn none(out: distinct i64[:], keys: const i64[:], vals: const i64[:]) {
    assert(out.len == keys.len);
    simd for i in out.len {
        var r = keys[i];
        if r < vals.len { r = vals[r]; }
        out[i] = r;
    }
}

// Indices of four widths, signed and not; elements of three, and bools.
fn widths(out: distinct i64[:], b8: const u8[:], b16: const u16[:], s32: const i32[:], u64s: const u64[:],
          bytes: const u8[:], wide: const f64[:], flags: const bool[:]) {
    assert(out.len == b8.len && b16.len == b8.len && s32.len == b8.len && u64s.len == b8.len);
    assert(bytes.len == 256 && wide.len == 256 && flags.len == 256);
    simd for i in out.len {
        let a = bytes[b8[i]];
        let b = wide[b16[i] & 255];
        let c = flags[s32[i] & 255];
        let d = bytes[u64s[i] % 256];
        out[i] = a + (b * 8.0) as i64 + (if c { 1000 } else { 0 }) + d * 7;
    }
}

// Indices the compiler knows the range of: a masked i64, a table's
// contents, a clamp. Inside a fixed array the gather needs no check, and
// what fits 32 bits is computed in 32-bit lanes; an index it knows nothing
// of keeps its type and its check.
fn ranges(out: distinct i64[:], xs: const f32[:], vals: const i64[:], keys: const i64[:]) {
    assert(out.len == xs.len && keys.len == xs.len && vals.len >= 64);
    simd for i in out.len {
        var a = (xs[i] * 300.0) as i64;
        a &= 15;
        let b = PERM[a] + (a >> 2);                 // 0 to 18: the check stays
        let c = PERM[(a + 1) & 15] * 3 + PERM[15 - a];
        var d = clamp(keys[i], 0, 63);
        if a > 7 { d = d / 2 + 1; }
        var e = keys[i] * 7;                        // nothing known
        if e < 0 || e >= vals.len { e = 5; }
        out[i] = vals[c] + vals[d] * 2 + vals[e & 63] + vals[e] + PERM[b % 16];
    }
}

// Fields of elements that are structs, and a walk along `next`.
fn nodes(out: distinct f32[:], start: const i32[:], ns: const Node[:]) {
    assert(out.len == start.len);
    simd for i in out.len {
        var at = start[i];
        var acc: f32 = 0.0;
        for step in 6 {
            let n = ns[at];
            if !n.live { break; }
            acc += n.w + ns[at].tag;
            at = n.next;
        }
        out[i] = acc + at;
    }
}

fn main() {
    var seed: u64 = 314159;
    for n in [0, 1, 7, 8, 9, 16, 33, 64, 71] {
        var xs: f32[>..] = [];
        var idx: i32[>..] = [];
        var keys: i64[>..] = [];
        var b8: u8[>..] = [];
        var b16: u16[>..] = [];
        var u64s: u64[>..] = [];
        var start: i32[>..] = [];
        for i in n {
            xs.push((next(seed) % 1024) / 1024.0);
            idx.push((next(seed) % 1000) as! i32);
            keys.push(if next(seed) % 4 == 0 { 1000000 + (next(seed) % 1000) as i64 } else { (next(seed) % 67) as i64 - 3 });
            b8.push((next(seed) & 255) as! u8);
            b16.push((next(seed) & 65535) as! u16);
            u64s.push(next(seed) * 2654435761);
            start.push((next(seed) % 24) as! i32);
        }
        var table: f32[>..] = [];
        var vals: i64[>..] = [];
        for i in 64 {
            table.push((next(seed) % 2001 - 1000.0) / 256.0);
            vals.push((next(seed) % 64) as i64);
        }
        var bytes: u8[>..] = [];
        var wide: f64[>..] = [];
        var flags: bool[>..] = [];
        for i in 256 {
            bytes.push((next(seed) & 255) as! u8);
            wide.push((next(seed) % 2001 - 1000.0) / 64.0);
            flags.push(next(seed) % 3 == 0);
        }
        var ns: Node[>..] = [];
        for i in 24 { ns.push(Node { (next(seed) % 100) / 16.0, (next(seed) % 24) as! i32, (next(seed) & 15) as! u8, next(seed) % 5 != 0 }); }
        var fo: f32[>..] = [];
        var io: i64[>..] = [];
        fo.resize(n, 0.0);
        io.resize(n, 0);
        lookup(fo, xs, table, idx);
        let a = sum_f32(fo);
        masked(io, keys, vals);
        let b = sum_i64(io);
        var empty: i64[>..] = [];
        for i in n { keys[i] = keys[i] + 5; }
        none(io, keys, empty);
        let c = sum_i64(io);
        widths(io, b8, b16, idx, u64s, bytes, wide, flags);
        let d = sum_i64(io);
        nodes(fo, start, ns);
        let e = sum_f32(fo);
        ranges(io, xs, vals, keys);
        let f = sum_i64(io);
        print(n, ": ", a, " ", b, " ", c, " ", d, " ", e, " ", f);
    }
}
