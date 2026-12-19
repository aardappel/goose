// Checked reads and appending writes of external binary formats, independent
// of from_bytes' image format. Slices and names borrow the input; no read
// allocates or copies bytes.
namespace binary;
import std;

// Negative offsets/sizes wrap above every valid slice length. Check the
// offset before subtracting, so even extreme inputs cannot wrap the range.
fn range_ok(data: const u8[:], at: i64, size: i64) -> bool {
    let start = at as! u64;
    start <= data.len as u64 && (size as! u64) <= data.len as u64 - start
}

// Offset reads return zero/an empty slice and false on an invalid range.
fn read_bytes(data: const u8[:], at: i64, size: i64) -> const u8[:], bool {
    if !range_ok(data, at, size) { return data[..0], false; }
    return data[at..at + size], true;
}
// Floats keep their bits exactly, NaN payloads included.
extern fn f32_of_bits(bits: u32) -> f32 = "gs_f32_from_bits";
extern fn f64_of_bits(bits: u64) -> f64 = "gs_f64_from_bits";
extern fn bits_of_f32(v: f32) -> u32 = "gs_f32_to_bits";
extern fn bits_of_f64(v: f64) -> u64 = "gs_f64_to_bits";

// Slice lengths are bounded well below i64.max (§10.4), so data.len - N never
// underflows; checking at < 0 first keeps even extreme offsets safe while
// letting BCE elide every index check on the N-byte slice.
checkfree fn read_u8(data: const u8[:], at: i64) -> u8, bool {
    if at < 0 || at >= data.len { return 0, false; }
    return data[at], true;
}
fn read_i8(data: const u8[:], at: i64) -> i8, bool {
    let value, ok = read_u8(data, at);
    return value as! i8, ok;
}
checkfree fn read_u16le(data: const u8[:], at: i64) -> u16, bool {
    if at < 0 || at > data.len - 2 { return 0, false; }
    let c = data[at..at + 2];
    return c[0] | (c[1] as u16 << 8), true;
}
fn read_i16le(data: const u8[:], at: i64) -> i16, bool {
    let value, ok = read_u16le(data, at);
    return value as! i16, ok;
}
checkfree fn read_u32le(data: const u8[:], at: i64) -> u32, bool {
    if at < 0 || at > data.len - 4 { return 0, false; }
    let c = data[at..at + 4];
    return c[0] | (c[1] as u32 << 8) | (c[2] as u32 << 16) | (c[3] as u32 << 24), true;
}
fn read_i32le(data: const u8[:], at: i64) -> i32, bool {
    let value, ok = read_u32le(data, at);
    return value as! i32, ok;
}
checkfree fn read_u64le(data: const u8[:], at: i64) -> u64, bool {
    if at < 0 || at > data.len - 8 { return 0, false; }
    let c = data[at..at + 8];
    return c[0] | (c[1] as u64 << 8) | (c[2] as u64 << 16) | (c[3] as u64 << 24) |
        (c[4] as u64 << 32) | (c[5] as u64 << 40) | (c[6] as u64 << 48) |
        (c[7] as u64 << 56), true;
}
fn read_i64le(data: const u8[:], at: i64) -> i64, bool {
    let value, ok = read_u64le(data, at);
    return value as! i64, ok;
}
fn read_f32le(data: const u8[:], at: i64) -> f32, bool {
    let bits, ok = read_u32le(data, at);
    return f32_of_bits(bits), ok;
}
fn read_f64le(data: const u8[:], at: i64) -> f64, bool {
    let bits, ok = read_u64le(data, at);
    return f64_of_bits(bits), ok;
}
checkfree fn read_u16be(data: const u8[:], at: i64) -> u16, bool {
    if at < 0 || at > data.len - 2 { return 0, false; }
    let c = data[at..at + 2];
    return (c[0] as u16 << 8) | c[1], true;
}
fn read_i16be(data: const u8[:], at: i64) -> i16, bool {
    let value, ok = read_u16be(data, at);
    return value as! i16, ok;
}
checkfree fn read_u32be(data: const u8[:], at: i64) -> u32, bool {
    if at < 0 || at > data.len - 4 { return 0, false; }
    let c = data[at..at + 4];
    return (c[0] as u32 << 24) | (c[1] as u32 << 16) | (c[2] as u32 << 8) | c[3], true;
}
fn read_i32be(data: const u8[:], at: i64) -> i32, bool {
    let value, ok = read_u32be(data, at);
    return value as! i32, ok;
}
checkfree fn read_u64be(data: const u8[:], at: i64) -> u64, bool {
    if at < 0 || at > data.len - 8 { return 0, false; }
    let c = data[at..at + 8];
    return (c[0] as u64 << 56) | (c[1] as u64 << 48) | (c[2] as u64 << 40) |
        (c[3] as u64 << 32) | (c[4] as u64 << 24) | (c[5] as u64 << 16) |
        (c[6] as u64 << 8) | c[7], true;
}
fn read_i64be(data: const u8[:], at: i64) -> i64, bool {
    let value, ok = read_u64be(data, at);
    return value as! i64, ok;
}
fn read_f32be(data: const u8[:], at: i64) -> f32, bool {
    let bits, ok = read_u32be(data, at);
    return f32_of_bits(bits), ok;
}
fn read_f64be(data: const u8[:], at: i64) -> f64, bool {
    let bits, ok = read_u64be(data, at);
    return f64_of_bits(bits), ok;
}

// Validate the entire field, then trim at its first NUL (or keep the full
// width if none). These are bytes: no encoding or padding validation is done.
fn read_name(data: const u8[:], at: i64, width: i64) -> const u8[:], bool {
    let field, ok = read_bytes(data, at, width);
    if !ok { return field, false; }
    var size = 0;
    while size < field.len && field[size] != 0 { size++; }
    return field[..size], true;
}

// A variable-width byte string must end in a NUL within this slice.
fn read_cstring(data: const u8[:], at: i64) -> const u8[:], bool {
    if !range_ok(data, at, 1) { return data[..0], false; }
    let tail = data[at..];
    let size = position(tail, 0);
    if size < 0 { return data[..0], false; }
    return tail[..size], true;
}

// Bounded 64-bit unsigned LEB128 (1..10 bytes); returns value, bytes consumed, ok.
// Accepts padded encodings up to 10 bytes; rejects truncation and values > u64.max.
fn read_uleb128(data: const u8[:], at: i64) -> u64, i64, bool {
    if !range_ok(data, at, 1) { return 0, 0, false; }
    let tail = data[at..];
    var value: u64 = 0;
    var shift = 0;
    var i = 0;
    while i < tail.len && i < 10 {
        let b = tail[i];
        if shift == 63 && b > 1 { return 0, 0, false; }
        value |= ((b & 0x7f) as u64) << shift;
        i++;
        if b < 0x80 { return value, i, true; }
        shift += 7;
    }
    return 0, 0, false;
}

// Bounded 64-bit signed LEB128 (1..10 bytes); returns value, bytes consumed, ok.
// Accepts padded encodings up to 10 bytes; rejects truncation and values outside i64.
fn read_sleb128(data: const u8[:], at: i64) -> i64, i64, bool {
    if !range_ok(data, at, 1) { return 0, 0, false; }
    let tail = data[at..];
    var value: u64 = 0;
    var shift = 0;
    var i = 0;
    while i < tail.len && i < 10 {
        let b = tail[i];
        i++;
        if shift == 63 {
            if b == 0x00 { return value as! i64, i, true; }
            if b == 0x7f { return (value | ((1 as u64) << 63)) as! i64, i, true; }
            return 0, 0, false;
        }
        value |= ((b & 0x7f) as u64) << shift;
        shift += 7;
        if b < 0x80 {
            if (b & 0x40) != 0 { value |= (~(0 as u64)) << shift; }
            return value as! i64, i, true;
        }
    }
    return 0, 0, false;
}

// Every read returns its own success flag. Failures leave pos unchanged, so
// callers may try another read. A name consumes its entire field width.
struct Reader { data: const u8[:], pos: i64 }
fn reader(data: const u8[:]) -> Reader { Reader { data, 0 } }

fn read_bytes(r: Reader&, size: i64) -> const u8[:], bool {
    let data, ok = read_bytes(r.data, r.pos, size);
    if ok { r.pos += size; }
    return data, ok;
}
// Advances pos past a successful read of size bytes.
fn advance(r: Reader&, ok: bool, size: i64) -> bool {
    if ok { r.pos += size; }
    return ok;
}
fn read_u8(r: Reader&) -> u8, bool {
    let value, ok = read_u8(r.data, r.pos);
    return value, advance(r, ok, 1);
}
fn read_i8(r: Reader&) -> i8, bool {
    let value, ok = read_i8(r.data, r.pos);
    return value, advance(r, ok, 1);
}
fn read_u16le(r: Reader&) -> u16, bool {
    let value, ok = read_u16le(r.data, r.pos);
    return value, advance(r, ok, 2);
}
fn read_i16le(r: Reader&) -> i16, bool {
    let value, ok = read_i16le(r.data, r.pos);
    return value, advance(r, ok, 2);
}
fn read_u32le(r: Reader&) -> u32, bool {
    let value, ok = read_u32le(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_i32le(r: Reader&) -> i32, bool {
    let value, ok = read_i32le(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_u64le(r: Reader&) -> u64, bool {
    let value, ok = read_u64le(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_i64le(r: Reader&) -> i64, bool {
    let value, ok = read_i64le(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_f32le(r: Reader&) -> f32, bool {
    let value, ok = read_f32le(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_f64le(r: Reader&) -> f64, bool {
    let value, ok = read_f64le(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_u16be(r: Reader&) -> u16, bool {
    let value, ok = read_u16be(r.data, r.pos);
    return value, advance(r, ok, 2);
}
fn read_i16be(r: Reader&) -> i16, bool {
    let value, ok = read_i16be(r.data, r.pos);
    return value, advance(r, ok, 2);
}
fn read_u32be(r: Reader&) -> u32, bool {
    let value, ok = read_u32be(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_i32be(r: Reader&) -> i32, bool {
    let value, ok = read_i32be(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_u64be(r: Reader&) -> u64, bool {
    let value, ok = read_u64be(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_i64be(r: Reader&) -> i64, bool {
    let value, ok = read_i64be(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_f32be(r: Reader&) -> f32, bool {
    let value, ok = read_f32be(r.data, r.pos);
    return value, advance(r, ok, 4);
}
fn read_f64be(r: Reader&) -> f64, bool {
    let value, ok = read_f64be(r.data, r.pos);
    return value, advance(r, ok, 8);
}
fn read_name(r: Reader&, width: i64) -> const u8[:], bool {
    let name, ok = read_name(r.data, r.pos, width);
    if ok { r.pos += width; }
    return name, ok;
}
fn read_cstring(r: Reader&) -> const u8[:], bool {
    let bytes, ok = read_cstring(r.data, r.pos);
    if ok { r.pos += bytes.len + 1; }
    return bytes, ok;
}
fn read_uleb128(r: Reader&) -> u64, bool {
    let value, count, ok = read_uleb128(r.data, r.pos);
    return value, advance(r, ok, count);
}
fn read_sleb128(r: Reader&) -> i64, bool {
    let value, count, ok = read_sleb128(r.data, r.pos);
    return value, advance(r, ok, count);
}
fn skip(r: Reader&, size: i64) -> bool {
    if !range_ok(r.data, r.pos, size) { return false; }
    r.pos += size;
    return true;
}

// Consumes size bytes from the parent; the child's position starts at zero.
// On failure, returns an empty reader and leaves the parent in place.
fn subreader(r: Reader&, size: i64) -> Reader, bool {
    let data, ok = read_bytes(r, size);
    return reader(data), ok;
}

// Writes append to out, the inverse of the reads: the le writes put the least
// significant byte first, the be writes the most significant.
fn write_u8(out: u8[>..]&, v: u8) { out.push(v); }
fn write_i8(out: u8[>..]&, v: i8) { out.push(v as! u8); }
fn write_u16le(out: u8[>..]&, v: u16) {
    let bytes: u8[2] = [v as! u8, (v >> 8) as! u8];
    out.append(bytes[..]);
}
fn write_i16le(out: u8[>..]&, v: i16) { write_u16le(out, v as! u16); }
fn write_u32le(out: u8[>..]&, v: u32) {
    let bytes: u8[4] = [v as! u8, (v >> 8) as! u8, (v >> 16) as! u8, (v >> 24) as! u8];
    out.append(bytes[..]);
}
fn write_i32le(out: u8[>..]&, v: i32) { write_u32le(out, v as! u32); }
fn write_u64le(out: u8[>..]&, v: u64) {
    let bytes: u8[8] = [
        v as! u8, (v >> 8) as! u8, (v >> 16) as! u8, (v >> 24) as! u8,
        (v >> 32) as! u8, (v >> 40) as! u8, (v >> 48) as! u8, (v >> 56) as! u8,
    ];
    out.append(bytes[..]);
}
fn write_i64le(out: u8[>..]&, v: i64) { write_u64le(out, v as! u64); }
fn write_f32le(out: u8[>..]&, v: f32) { write_u32le(out, bits_of_f32(v)); }
fn write_f64le(out: u8[>..]&, v: f64) { write_u64le(out, bits_of_f64(v)); }
fn write_u16be(out: u8[>..]&, v: u16) {
    let bytes: u8[2] = [(v >> 8) as! u8, v as! u8];
    out.append(bytes[..]);
}
fn write_i16be(out: u8[>..]&, v: i16) { write_u16be(out, v as! u16); }
fn write_u32be(out: u8[>..]&, v: u32) {
    let bytes: u8[4] = [(v >> 24) as! u8, (v >> 16) as! u8, (v >> 8) as! u8, v as! u8];
    out.append(bytes[..]);
}
fn write_i32be(out: u8[>..]&, v: i32) { write_u32be(out, v as! u32); }
fn write_u64be(out: u8[>..]&, v: u64) {
    let bytes: u8[8] = [
        (v >> 56) as! u8, (v >> 48) as! u8, (v >> 40) as! u8, (v >> 32) as! u8,
        (v >> 24) as! u8, (v >> 16) as! u8, (v >> 8) as! u8, v as! u8,
    ];
    out.append(bytes[..]);
}
fn write_i64be(out: u8[>..]&, v: i64) { write_u64be(out, v as! u64); }
fn write_f32be(out: u8[>..]&, v: f32) { write_u32be(out, bits_of_f32(v)); }
fn write_f64be(out: u8[>..]&, v: f64) { write_u64be(out, bits_of_f64(v)); }
fn write_uleb128(out: u8[>..]&, v: u64) {
    var x = v;
    loop {
        let b = (x & 0x7f) as u8;
        x >>= 7;
        if x == 0 {
            out.push(b);
            return;
        }
        out.push(b | 0x80);
    }
}
fn write_sleb128(out: u8[>..]&, v: i64) {
    var x = v;
    loop {
        let b = (x & 0x7f) as u8;
        x >>= 7;
        if (x == 0 && (b & 0x40) == 0) || (x == -1 && (b & 0x40) != 0) {
            out.push(b);
            return;
        }
        out.push(b | 0x80);
    }
}
