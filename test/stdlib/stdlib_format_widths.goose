// runtime-debug: every negative width means no padding, including i64.min;
// ordinary widths keep the sign before padding in every integer base.
import std;

let MIN = -9223372036854775807 - 1;
let WIDTHS = [MIN, MIN + 1, MIN + 63, MIN + 64, -64, -1, 0, 1, 2, 19, 20, 64, 65, 80];
let PADS: u8[2] = [' ', '0'];

fn expected(raw: const u8[:], width: i64, padc: u8) -> u8[>..] {
    var out: u8[>..] = [];
    let negative = raw[0] == '-';
    if negative { out.push('-'); }
    if width > raw.len {
        for i in width - raw.len { out.push(padc); }
    }
    out.append(raw[if negative { 1 } else { 0 }..]);
    return out;
}

fn signed(v: i64, base: i64, raw: const u8[:]) -> i64 {
    for width in WIDTHS {
        for padc in PADS {
            // Existing contents are not part of the requested width. The
            // limited buffer also makes a spurious huge padding count fail
            // promptly, without consuming a data stack's reservation.
            var out: u8[..96] = [];
            out.append("<");
            format_int(out, v, base, width, padc);
            out.push('>');
            assert(out == str("<", expected(raw, width, padc), ">"));
        }
    }
    return WIDTHS.len * 2;
}

fn unsigned(v: u64, base: i64, raw: const u8[:]) -> i64 {
    for width in WIDTHS {
        for padc in PADS {
            var out: u8[..96] = [];
            out.append("<");
            format_uint(out, v, base, width, padc);
            out.push('>');
            assert(out == str("<", expected(raw, width, padc), ">"));
        }
    }
    return WIDTHS.len * 2;
}

fn main() {
    var checks = 0;
    checks += signed(-42, 10, "-42");
    checks += signed(-42, 16, "-2a");
    checks += signed(-1, 2, "-1");
    checks += signed(0, 10, "0");
    checks += signed(42, 8, "52");
    checks += signed(42, 36, "16");
    checks += signed(MIN, 10, "-9223372036854775808");
    checks += signed(MIN, 16, "-8000000000000000");
    checks += signed(MIN, 2, "-1000000000000000000000000000000000000000000000000000000000000000");
    checks += signed(9223372036854775807, 10, "9223372036854775807");
    checks += unsigned(0, 2, "0");
    checks += unsigned(42, 10, "42");
    checks += unsigned(42, 16, "2a");
    checks += unsigned(18446744073709551615, 10, "18446744073709551615");
    checks += unsigned(18446744073709551615, 16, "ffffffffffffffff");
    checks += unsigned(18446744073709551615, 2, "1111111111111111111111111111111111111111111111111111111111111111");
    var grow: u8[>..] = [];
    format_int(grow, -42, 10, MIN);
    assert(grow == "-42");
    grow.clear();
    format_uint(grow, 42, 16, MIN);
    assert(grow == "2a");
    checks += 2;
    print(checks, " integer width checks");
}
