// The decoder reports how many bytes each maximal subpart consumes as
// well as its code point. Advancing by that count must make progress and
// leave the first nonmatching byte for the next call.
import std;

fn show(s: u8[:]) {
    var line: u8[>..] = [];
    var i = 0;
    while i < s.len {
        let cp, n = decode_utf8(s[i..]);
        assert(n > 0 && n <= s.len - i);
        if line.len > 0 { line.push(' '); }
        format_int(line, cp, 16);
        line.push(':');
        format_int(line, n);
        i += n;
    }
    let cp, n = decode_utf8(s[i..]);
    assert(cp == 0 && n == 0);
    print(line);
}

fn main() {
    let cp, n = decode_utf8("");
    print(cp, " ", n);
    show([0, 0x7F]);
    show("Aé€😀");
    show([0xEF, 0xBF, 0xBD, 0xFF]);           // encoded U+FFFD; malformed byte
    show([0xC3, 'A']);                        // invalid second byte
    show([0xC3]);                             // truncated two-byte sequence
    show([0xE2, 0x82]);                       // truncated three-byte sequence
    show([0xE2, 0x82, 'x']);                   // invalid third byte
    show([0xF0, 0x9F, 0x98]);                 // truncated four-byte sequence
    show([0xF0, 0x9F, 0x98, 'a']);            // invalid fourth byte
    show([0x80, 0xBF, 0xC0, 0xC1, 0xF5, 0xFF]);
    show([0xE0, 0x80, 0xAF]);                 // overlong three-byte sequence
    show([0xF0, 0x80, 0x80, 0xAF]);           // overlong four-byte sequence
    show([0xED, 0xA0, 0x80]);                 // surrogate
    show([0xF4, 0x90, 0x80, 0x80]);           // past U+10FFFF
    show([0xC2, 0x80, 0xDF, 0xBF]);           // U+0080, U+07FF
    show([0xE0, 0xA0, 0x80, 0xED, 0x9F, 0xBF]);  // U+0800, U+D7FF
    show([0xEE, 0x80, 0x80, 0xEF, 0xBF, 0xBF]);  // U+E000, U+FFFF
    show([0xF0, 0x90, 0x80, 0x80, 0xF4, 0x8F, 0xBF, 0xBF]);  // U+10000, U+10FFFF
}
