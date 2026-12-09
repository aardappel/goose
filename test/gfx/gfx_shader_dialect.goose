// The shader dialect's integer bit functions, bool conversions, function
// prototypes, constant expressions in layouts, uimage2D, and atomics whose
// results are used, run by compute shaders with the gfx module, headless.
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

    // Per value: its bit count, lowest and highest bit, as int * 100 plus as
    // uint, and its bits reversed; fields extracted and inserted; whether the
    // vector forms agree with the scalar ones. Then bool conversions both ways, and the
    // value complemented into a 4 x 4 uimage2D.
    let dialect = embed_shader("comp", """
        #define BASE 1
        #define WIDE 16
        layout(local_size_x = WIDE / 2, local_size_y = (BASE << 1) - 1) in;
        layout(std430, set = 0, binding = BASE - 1) readonly buffer Values { int values[]; };
        layout(set = 1, binding = BASE - 1, r32ui) uniform writeonly uimage2D grid;
        layout(std430, set = 1, binding = BASE) buffer Bits { ivec4 bits[]; };
        layout(std430, set = 1, binding = BASE * 2) buffer Bools { uvec4 bools[]; };

        ivec4 queries(int v);
        ivec4 fields(int v);
        bool vectors_agree(int);
        uint twice(uint x);
        float twice(float x);

        void main() {
            uint i = gl_GlobalInvocationID.x;
            int v = values[i];
            uint u = uint(v);
            bits[i * 3u] = queries(v);
            bits[i * 3u + 1u] = fields(v);
            bits[i * 3u + 2u] = ivec4(bitfieldExtract(v, 5, 0), int(bitfieldInsert(u, 0xA5u, 8, 8)),
                                      bitfieldInsert(v, -1, 30, 2), int(vectors_agree(v)));
            bool odd = (v & 1) != 0;
            bvec3 signs = bvec3(v < 0, v == 0, v > 0);
            bools[i * 2u] = uvec4(uint(odd), uint(int(odd) * 7), twice(uint(float(odd) * 2.5)),
                                  uint(bool(v)) | uint(bool(float(v) * 0.5)) << 1u);
            bools[i * 2u + 1u] = uvec4(uvec3(signs) * uvec3(1u, 10u, 100u), uint(twice(dot(vec3(signs), vec3(1.0)))));
            imageStore(grid, ivec2(int(i) % 4, int(i) / 4), uvec4(~u));
        }

        // bitCount, findLSB, findMSB, bitfieldReverse
        ivec4 queries(int v) {
            uint u = uint(v);
            return ivec4(bitCount(v) * 100 + bitCount(u), findLSB(v) * 100 + findLSB(u),
                         findMSB(v) * 100 + findMSB(u), bitfieldReverse(v));
        }

        ivec4 fields(int v) {
            uint u = uint(v);
            return ivec4(bitfieldExtract(v, 4, 8), int(bitfieldExtract(u, 4, 8)), bitfieldExtract(v, 0, 32),
                         int(bitfieldExtract(u, 28, 4)));
        }

        bool vectors_agree(int v) {
            ivec4 a = ivec4(v, v ^ 0x55, ~v, v * 3);
            uvec4 b = uvec4(a);
            bool ok = all(equal(bitCount(a), ivec4(bitCount(a.x), bitCount(a.y), bitCount(a.z), bitCount(a.w))));
            ok = ok && all(equal(findLSB(b.xyz), ivec3(findLSB(b.x), findLSB(b.y), findLSB(b.z))));
            ok = ok && all(equal(findMSB(a.xy), ivec2(findMSB(a.x), findMSB(a.y))));
            ok = ok && all(equal(findMSB(b), ivec4(findMSB(b.x), findMSB(b.y), findMSB(b.z), findMSB(b.w))));
            ok = ok && all(equal(bitfieldReverse(b.zw), uvec2(bitfieldReverse(b.z), bitfieldReverse(b.w))));
            ok = ok && bitfieldReverse(uint(v)) == uint(bitfieldReverse(v));
            ok = ok && all(equal(bitfieldExtract(a, 3, 9), ivec4(bitfieldExtract(a.x, 3, 9), bitfieldExtract(a.y, 3, 9),
                                                                 bitfieldExtract(a.z, 3, 9), bitfieldExtract(a.w, 3, 9))));
            ok = ok && all(equal(bitfieldInsert(b.xy, uvec2(7u), 4, 3),
                                 uvec2(bitfieldInsert(b.x, 7u, 4, 3), bitfieldInsert(b.y, 7u, 4, 3))));
            return ok;
        }

        uint twice(uint x) { return x * 2u; }
        float twice(float x) { return x * 2.0; }
        """);
    let values: i32[16] = [0, 1, -1, 2, -2, 6, 2147483647, -2147483647 - 1, 240, -256, 12345678,
                           -12345678, 3, -3, 1431655765, -1431655766];
    let input = gfx::buffer(gfx::BUFFER_COMPUTE_READ, bytes_of(values));
    let grid = gfx::texture2d(4, 4, gfx::R32UI, gfx::COMPUTE_WRITE);
    let bits = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 48 * 16, "");
    let bools = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 32 * 16, "");
    let outs: gfx::Buffer[2] = [bits, bools];
    let images: gfx::Texture[1] = [grid];
    gfx::begin_compute(outs, images);
    gfx::bind(gfx::compute_pipeline(dialect));
    gfx::bind_storage_buffer(gfx::COMPUTE, 0, input);
    gfx::dispatch(2, 1, 1);
    gfx::end_compute();
    var b: i32[>..] = [];
    gfx::read_buffer(bits, b, 48 * 4);
    for i in 16 { print(values[i], ": ", b[i * 12..i * 12 + 12]); }
    var flags: u32[>..] = [];
    gfx::read_buffer(bools, flags, 32 * 4);
    for i in 16 { print("bools of ", values[i], ": ", flags[i * 8..i * 8 + 8]); }
    var cells: u32[>..] = [];
    gfx::read_texture(grid, cells);
    var complemented = 0;
    for i in 16 {
        if cells[i] == ~(values[i] as u32) { complemented++; }
    }
    print("uimage2D: ", complemented, " of 16 texels complemented");

    // Atomics whose results are used, by 256 invocations.
    let atomics = embed_shader("comp", """
        layout(local_size_x = 64) in;
        layout(std430, set = 1, binding = 0) buffer Counters { uint count[]; };
        layout(std430, set = 1, binding = 1) buffer Items { uint items[]; };
        layout(std430, set = 1, binding = 2) buffer Pairs { uint pairs[]; };
        layout(std430, set = 1, binding = 3) buffer Pages { uint pages[]; };
        layout(std430, set = 1, binding = 4) buffer Winners { uint winners[]; };
        layout(std430, set = 1, binding = 5) buffer Seen { uint seen[]; };
        layout(std430, set = 1, binding = 6) buffer Totals { int totals[]; };
        layout(std430, set = 1, binding = 7) buffer Order { uint order[]; };
        shared uint next_slot;

        void main() {
            uint i = gl_GlobalInvocationID.x;
            if (gl_LocalInvocationIndex == 0u) next_slot = 0u;
            barrier();
            // An append list of every third invocation.
            if (i % 3u == 0u) items[atomicAdd(count[0], 1u)] = i;
            // Two slots at once.
            uint slot = atomicAdd(count[1], 2u);
            pairs[slot] = i;
            pairs[slot + 1u] = i * 10u;
            // One winner per page: the first to swap its id in.
            if (i >= 256u) {
            } else if (atomicCompSwap(pages[i % 16u], 0u, i + 1u) == 0u) {
                winners[atomicAdd(count[2], 1u)] = i;
            }
            // A chain of exchanges hands each value but the last one back once.
            seen[atomicAdd(count[3], 1u) + 1u] = atomicExchange(seen[0], i + 1u);
            // Every invocation subtracts one, seeing each earlier total once.
            totals[atomicAdd(count[4], 1u)] = atomicAdd(totals[256], -1);
            // Tickets: one iteration per ticket under 100, over all invocations.
            while (atomicAdd(count[5], 1u) < 100u) {
                atomicAdd(count[6], 1u);
            }
            // A slot in the workgroup, through shared memory.
            order[(i / 64u) * 64u + atomicAdd(next_slot, 1u)] = gl_LocalInvocationIndex;
            // A maximum, raised by at least one invocation.
            if (atomicMax(count[7], i + 1u) <= i) atomicAdd(count[8], 1u);
        }
        """);
    let count = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 16 * 4, "");
    let items = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 256 * 4, "");
    let pairs = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 512 * 4, "");
    let pages = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 16 * 4, "");
    let winners = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 16 * 4, "");
    let seen = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 257 * 4, "");
    let totals = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 257 * 4, "");
    let order = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 256 * 4, "");
    let rw: gfx::Buffer[8] = [count, items, pairs, pages, winners, seen, totals, order];
    gfx::begin_compute(rw);
    gfx::bind(gfx::compute_pipeline(atomics));
    gfx::dispatch(4, 1, 1);
    gfx::end_compute();

    var c: u32[>..] = [];
    gfx::read_buffer(count, c, 16);
    var appended: u32[>..] = [];
    gfx::read_buffer(items, appended, c[0]);
    sort(appended);
    var thirds = appended.len == 86;
    for k in appended.len { thirds = thirds && appended[k] == k * 3; }
    print("append list: ", c[0], " items, every third invocation once ", thirds);

    var p: u32[>..] = [];
    gfx::read_buffer(pairs, p, 512);
    var firsts: u32[>..] = [];
    var paired = c[1] == 512;
    for k in 256 {
        firsts.push(p[2 * k]);
        paired = paired && p[2 * k + 1] == p[2 * k] * 10;
    }
    sort(firsts);
    for k in 256 { paired = paired && firsts[k] == k; }
    print("slot pairs: ", c[1], " slots, each invocation's two together ", paired);

    var pg: u32[>..] = [];
    var w: u32[>..] = [];
    gfx::read_buffer(pages, pg, 16);
    gfx::read_buffer(winners, w, 16);
    var won = c[2] == 16;
    for k in 16 {
        won = won && pg[k] != 0 && (pg[k] - 1) % 16 == k && contains(w, pg[k] - 1);
    }
    print("compare-and-swap: ", c[2], " winners, one per page, each the page's value ", won);

    var s: u32[>..] = [];
    gfx::read_buffer(seen, s, 257);
    sort(s);
    var chained = c[3] == 256;
    for k in 257 { chained = chained && s[k] == k; }
    print("exchanges: every value seen once ", chained);

    var t: i32[>..] = [];
    gfx::read_buffer(totals, t, 257);
    let last = t[256];
    var earlier = t[..256];
    sort(earlier);
    var counted = c[4] == 256 && last == -256;
    for k in 256 { counted = counted && earlier[k] == k - 255; }
    print("signed adds: final ", last, ", every earlier total seen once ", counted);

    print("tickets: ", c[5], " drawn, ", c[6], " iterations");

    var o: u32[>..] = [];
    gfx::read_buffer(order, o, 256);
    var slotted = true;
    for g in 4 {
        var group = o[g * 64..g * 64 + 64];
        sort(group);
        for k in 64 { slotted = slotted && group[k] == k; }
    }
    print("shared slots: each workgroup's 64 once ", slotted);
    print("maximum: ", c[7], ", raised ", c[8] >= 1);
    gfx::close();
}
