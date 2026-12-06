// New buffers hold their data and zeros after it, headless, even where they
// take memory a released buffer full of other bytes held: a buffer larger
// than the zeros gfx copies from at a time, with data of a length that is no
// multiple of 4 before them, so the zeros start off a word boundary; one of
// zeros alone; and the data of buffers made before and after both intact.
import std;
import os;
import gfx;

fn open_or_skip() -> bool {
    if gfx::open_headless(16, 16) { return true; }
    write_stderr(str("gfx: ", gfx::error(), "\n"));
    return false;
}

// Whether `n` bytes of b from `offset` are all zero.
fn zeros_at(b: gfx::Buffer, offset: i64, n: i64) -> bool {
    var raw: u8[>..] = [];
    raw.resize(n, 255);
    gfx::read_buffer(b, offset, raw);
    var zero = true;
    for v in raw { zero = zero && v == 0; }
    zero
}

fn main() {
    guard open_or_skip() else { return; }
    // Memory a later buffer may be given, full of bytes that are not zero.
    var junk: u8[>..] = [];
    junk.resize(10 << 20, 0xab);
    for k in 3 {
        let old = gfx::buffer(gfx::BUFFER_COMPUTE_READ, junk);
        gfx::flush();
        gfx::release(old);
    }
    gfx::flush();
    let first: u8[5] = [1, 2, 3, 4, 5];
    let before = gfx::buffer(gfx::BUFFER_COMPUTE_READ, 64, first);
    let data: u8[7] = [10, 20, 30, 40, 50, 60, 70];
    let size = (9 << 20) + 6;
    let big = gfx::buffer(gfx::BUFFER_COMPUTE_READ, size, data);
    let empty = gfx::buffer(gfx::BUFFER_COMPUTE_WRITE, 5 << 20, "");
    let after = gfx::buffer(gfx::BUFFER_COMPUTE_READ, 9, data);
    var head: u8[>..] = [];
    head.resize(7, 0);
    gfx::read_buffer(big, 0, head);
    print("data first: ", head == data);
    print("zeros after it, through the word boundary: ", zeros_at(big, 7, 4093));
    print("zeros across the copies: ", zeros_at(big, (4 << 20) - 8, 16), " ",
          zeros_at(big, (8 << 20) - 8, 16));
    print("zeros to the last byte: ", zeros_at(big, size - 4096, 4096));
    print("a buffer of zeros alone: ", zeros_at(empty, 0, 4096), " ",
          zeros_at(empty, (5 << 20) - 4096, 4096));
    var a: u8[>..] = [];
    a.resize(5, 0);
    gfx::read_buffer(before, 0, a);
    var b: u8[>..] = [];
    b.resize(9, 255);
    gfx::read_buffer(after, 0, b);
    print("before and after: ", a == first, " ", b[0..7] == data, " ", b[7], " ", b[8]);
    gfx::close();
}
