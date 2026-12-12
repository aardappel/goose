// runtime-debug: packed fields, valid-bit boundaries and failed operations.
import binary;

fn main() {
    // 101 | 111000001 | 11, followed by two padding bits.
    var out: u8[>..] = [];
    var n = 0;
    assert(binary::write_bits(out, n, 5, 3));
    assert(binary::write_bits(out, n, 449, 9));
    assert(binary::write_bits(out, n, 3, 2));
    assert(n == 14 && out.len == 2 && out[0] == 0xbc && out[1] == 0x1c);

    var r = binary::bit_reader(out, n);
    let a, oka = binary::read_bits(r, 3);
    let b, okb = binary::read_bits(r, 9);
    assert(oka && a == 5 && okb && b == 449);
    let past, failed = binary::read_bits(r, 3);
    assert(!failed && past == 0 && r.pos == 12);
    let c, okc = binary::read_bits(r, 2);
    assert(okc && c == 3 && r.pos == n);
    let padding, okpad = binary::read_bits(r, 1);
    assert(!okpad && padding == 0 && r.pos == n);

    // Check every alignment and width against the bits of a known word,
    // not just the inverse operation. The stream has a byte prefix.
    let word: u64 = 0xfedcba9876543210;
    for lead in 8 {
        for width in 1..65 {
            var buf: u8[>..] = [0x42];
            var size = 8;
            if lead > 0 { assert(binary::write_bits(buf, size, 0, lead)); }
            let value = word >> (64 - width);
            assert(binary::write_bits(buf, size, value, width));
            assert(size == 8 + lead + width && buf.len == (size + 7) / 8 && buf[0] == 0x42);
            for i in 8..buf.len * 8 {
                let k = i - 8 - lead;
                let want = if k >= 0 && k < width { word >> (63 - k) & 1 } else { 0 };
                assert((buf[i / 8] >> (7 - i % 8) & 1) == want);
            }
            var bits = binary::bit_reader(buf, size);
            bits.pos = 8 + lead;
            let got, ok = binary::read_bits(bits, width);
            assert(ok && got == value && bits.pos == size);
        }
    }

    // The caller may supply a partially used byte with dirty padding.
    var tail: u8[>..] = [0xff];
    var count = 3;
    for width in [-1, 0, 65, 9223372036854775807, -9223372036854775807 - 1] {
        assert(!binary::write_bits(tail, count, 0, width));
        var bad = binary::bit_reader(tail, 3);
        let v, ok = binary::read_bits(bad, width);
        assert(!ok && v == 0 && bad.pos == 0);
    }
    assert(!binary::write_bits(tail, count, 8, 3));
    assert(!binary::write_bits(tail, count, 0x8000000000000000, 63));
    assert(count == 3 && tail.len == 1 && tail[0] == 0xff);
    assert(binary::write_bits(tail, count, 0, 1));
    assert(count == 4 && tail[0] == 0xe0);
    for size in [-9223372036854775807 - 1, -1, 0, 9, 9223372036854775807] {
        var wrong = size;
        assert(!binary::write_bits(tail, wrong, 1, 1));
        assert(wrong == size && tail.len == 1 && tail[0] == 0xe0);
        var bad = binary::bit_reader(tail, size);
        let v, ok = binary::read_bits(bad, 1);
        assert(!ok && v == 0 && bad.pos == 0);
        bad.nbits = 4;
        bad.pos = if size == 0 { 5 } else { size };
        let saved = bad.pos;
        let x, valid = binary::read_bits(bad, 1);
        assert(!valid && x == 0 && bad.pos == saved);
    }
    print("binary: packed fields passed");
}
