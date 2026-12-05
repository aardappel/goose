// runtime-debug: stdlib/hex.goose against RFC 4648's base16 vectors and a
// plain codec written here: every byte value, round trips at every length
// to 200 and some long ones (every mix of the steps of 64, 16 and 8 bytes
// and of bytes left over) back from either case and mixed case, every byte
// at every position of valid texts, random texts of digits and other bytes,
// appending after what the builder holds, and invalid input leaving the
// builder as it was. The runner also builds this file with clang at each
// instruction-set level of the simd functions.
import std;
import hex;

let LOWER = "0123456789abcdef";
let UPPER = "0123456789ABCDEF";

// RFC 4648 §8, a nibble at a time.
fn plain_encode(out: u8[>..]&, s: const u8[:], digits: const u8[:]) {
    for c in s {
        out.push(digits[c >> 4]);
        out.push(digits[c & 15]);
    }
}

fn plain_value(c: u8) -> i64 {
    let v = position(LOWER, c);
    return if v >= 0 { v } else { position(UPPER, c) };
}

fn plain_decode(out: u8[>..]&, s: const u8[:]) -> bool {
    guard s.len % 2 == 0 else { return false; }
    var bytes: u8[>..] = [];
    var i = 0;
    while i < s.len {
        let a = plain_value(s[i]);
        let b = plain_value(s[i + 1]);
        guard a >= 0 && b >= 0 else { return false; }
        bytes.push((a * 16 + b) as! u8);
        i += 2;
    }
    out.append(bytes);
    return true;
}

var checks = 0;

fn check_text(text: const u8[:], prefix: const u8[:]) {
    var got: u8[>..] = [];
    var want: u8[>..] = [];
    got.append(prefix);
    want.append(prefix);
    let ok = hex::decode(got, text);
    let want_ok = plain_decode(want, text);
    if ok != want_ok || got != want { abort(str("decode ", text, ": ", ok, " ", got)); }
    checks++;
}

fn check_back(text: const u8[:], bytes: const u8[:]) {
    var back: u8[>..] = [];
    back.append("x");
    if !hex::decode(back, text) || back[1..] != bytes || back[0] != 'x' {
        abort(str("round trip of ", bytes.len, " bytes"));
    }
}

fn check_bytes(bytes: const u8[:]) {
    var lower: u8[>..] = [];
    var upper: u8[>..] = [];
    plain_encode(lower, bytes, LOWER);
    plain_encode(upper, bytes, UPPER);
    var text: u8[>..] = [];
    text.append("pre");
    hex::encode(text, bytes);
    if text[3..] != lower || text[..3] != "pre" { abort(str("encode of ", bytes.len, " bytes")); }
    // Back from either case, and from both mixed.
    var mixed: u8[>..] = [];
    for c, i in lower { mixed.push(if i % 3 == 0 { upper[i] } else { c }); }
    check_back(lower, bytes);
    check_back(upper, bytes);
    check_back(mixed, bytes);
    checks++;
}

fn main() {
    // RFC 4648 §10: its uppercase decoded, and encoded in lowercase.
    let vectors = ["", "f", "fo", "foo", "foob", "fooba", "foobar"];
    let rfc = ["", "66", "666F", "666F6F", "666F6F62", "666F6F6261", "666F6F626172"];
    var line: u8[>..] = [];
    for v, i in vectors {
        var back: u8[>..] = [];
        let ok = hex::decode(back, rfc[i]);
        var text: u8[>..] = [];
        hex::encode(text, v);
        format(line, if i > 0 { " " } else { "" }, "\"", text, "\"", if ok && back == v { "" } else { "!" });
        check_bytes(v);
    }
    print(line);

    // Every byte value.
    var all: u8[>..] = [];
    for b in 256 { all.push(b as u8); }
    var text: u8[>..] = [];
    hex::encode(text, all);
    print(text[..24], "...", text[text.len - 8..], " ", text.len);
    check_bytes(all);

    var r = rng { 2024 };
    var bytes: u8[>..] = [];
    for round in 2 {
        for n in 200 {
            bytes.clear();
            for i in n { bytes.push(r.rand_int(256) as u8); }
            check_bytes(bytes);
        }
    }
    for n in [1000, 1001, 4099, 65553] {
        bytes.clear();
        for i in n { bytes.push(r.rand_int(256) as u8); }
        check_bytes(bytes);
    }

    // Every byte at every position of the texts of 0 to 6 bytes; of 8, 15,
    // 16, 17, 24 and 32, around the steps of 8 and 16; and of 64 and 89, a
    // 64-byte step alone and with one of 16, one of 8 and a byte after it.
    var mutated: u8[>..] = [];
    for n in [0, 1, 2, 3, 4, 5, 6, 8, 15, 16, 17, 24, 32, 64, 89] {
        bytes.clear();
        for i in n { bytes.push(r.rand_int(256) as u8); }
        text.clear();
        hex::encode(text, bytes);
        check_text(text, "");
        for p in text.len {
            for c in 256 {
                mutated.clear();
                mutated.append(text);
                mutated[p] = c as u8;
                check_text(mutated, "ab");
            }
        }
    }
    // Digits of both cases, now and then another byte, at every length to
    // 40, odd ones too, and some to 400; and short runs of any bytes.
    for round in 22000 {
        let n = r.rand_int(if round < 20000 { 41 } else { 401 });
        let other = if round < 20000 { 50 } else { 400 };
        mutated.clear();
        for i in n {
            let k = r.rand_int(other);
            mutated.push(if k == 0 { r.rand_int(256) as u8 } else if k % 2 == 1 { LOWER[r.rand_int(16)] } else { UPPER[r.rand_int(16)] });
        }
        check_text(mutated, "");
    }
    for round in 5000 {
        let n = r.rand_int(13);
        mutated.clear();
        for i in n { mutated.push(r.rand_int(256) as u8); }
        check_text(mutated, "");
    }
    print(checks, " checks against the plain codec");

    // By hand: true when valid, and what was appended. "Goose", and "Goose
    // byte by byte", which is long enough for a 16-byte step. The texts with
    // something between the digits are of even length, so that it is what is
    // between them that is refused.
    let cases = ["476f6f7365", "476F6F7365", "476f6F7365", "", "4", "476", "476g", "g476",
                 "47 6f 73", "47:6f:73", "0x476f", "47\n6f\n",
                 "476f6f736520627974652062792062797465", "476f6f73652062797465206279206279746G"];
    for c in cases {
        var out: u8[>..] = [];
        out.append("<");
        let ok = hex::decode(out, c);
        out.append(">");
        line.clear();
        format_replaced(line, c, "\n", "\\n");
        format(line, " ", ok, " ", out);
        print(line);
    }
    var long: u8[>..] = [];
    for i in 1000 { long.append("a5"); }
    long[1999] = 'G';
    var kept: u8[>..] = [];
    kept.append("x");
    let late = hex::decode(kept, long);
    print("a bad last character of 2000: ", late, " ", kept.len);
    long[1999] = '5';
    long[0] = 'G';
    let early = hex::decode(kept, long);
    print("a bad first one: ", early, " ", kept.len);
    long[0] = 'a';
    let fixed = hex::decode(kept, long);
    print("then all good: ", fixed, " ", kept.len);
}
