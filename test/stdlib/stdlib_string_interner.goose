// runtime-debug: owned byte strings, stable bidirectional IDs and arena growth.
import dictionary;

fn inspect(p: const string_interner&, id: i64, spelling: const u8[:]) {
    assert(p.lookup(spelling) == id);
    assert(p.resolve(id) == spelling);
}

fn main() {
    var p = string_interner {};
    assert(p.lookup("") == -1 && p.count() == 0);
    assert(p.intern("") == 0 && p.intern("") == 0);
    var line: u8[>..] = [];
    line.append("alphabet");
    let first = p.intern(line);
    let saved = p.resolve(first);
    line.clear();
    line.append("beta");
    assert(p.intern(line) == 2);
    inspect(p, first, "alphabet");
    // A slice into this interner is also valid input, even on a miss.
    assert(p.intern(saved[0..5]) == 3);
    inspect(p, 3, "alpha");
    assert(p.lookup("absent") == -1 && p.count() == 4);

    // Reuse the same four bytes for every insertion; this covers embedded
    // zeros and invalid UTF-8. The second pass probes in reverse after many
    // dictionary growths and compares against the original insertion order.
    var raw: u8[4] = [0, 0, 0, 255];
    for i in 513 {
        raw[1] = (i & 255) as u8;
        raw[2] = (i >> 8) as u8;
        assert(p.intern(raw) == 4 + i);
    }
    let bytes = p.bytes.len;
    for j in 513 {
        let i = 512 - j;
        raw[1] = (i & 255) as u8;
        raw[2] = (i >> 8) as u8;
        inspect(p, 4 + i, raw);
        assert(p.intern(raw) == 4 + i);
    }
    assert(p.count() == 517 && p.bytes.len == bytes);
    assert(saved == "alphabet" && p.resolve(0).len == 0);
    var other = string_interner {};
    assert(other.intern("other") == 0 && other.lookup("alphabet") == -1);
    print("ok");
}
