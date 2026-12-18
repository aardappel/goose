// runtime-debug: printf-style patterns over strings, integers and floats.
// The text is whatever format_int, format_uint and format_flt write.
import std;
import fmt;

fn check(got: u8[:], want: u8[:]) {
    if got != want { abort(str("got '", got, "' want '", want, "'")); }
}

fn flt(v: f64, d: i64) -> u8[>..] {
    var out: u8[>..] = [];
    format_flt(out, v, d);
    return out;
}

fn main() {
    check(fmt::format(""), "");
    check(fmt::format("hello"), "hello");
    check(fmt::format("%%"), "%");
    check(fmt::format("%%%%"), "%%");
    check(fmt::format("100%% done"), "100% done");
    check(fmt::format("%d%%", 100), "100%");

    check(fmt::format("%s", "goose"), "goose");
    check(fmt::format("[%s]", ""), "[]");
    check(fmt::format("caf\xc3\xa9 %s", "x"), "caf\xc3\xa9 x");
    var name: u8[>..] = [];
    name.append("goose");
    check(fmt::format("[%s]", name), "[goose]");
    check(fmt::format("[%s]", name[0..3]), "[goo]");
    let bytes: u8[4] = ['a', 'b', 'c', 'd'];
    check(fmt::format("%s", bytes), "abcd");
    var lim: u8[..4] = "hi";
    check(fmt::format("%s", lim), "hi");
    var gs: u8[>..<] = [];
    gs.append("xy");
    check(fmt::format("%s", gs), "xy");
    let one: u8[1] = ['A'];
    check(fmt::format("%s", one), "A");
    let byte: u8 = 'A';
    check(fmt::format("%d", byte), "65");

    check(fmt::format("%d", 0), "0");
    check(fmt::format("%d", -42), "-42");
    check(fmt::format("a%db", 7), "a7b");
    check(fmt::format("%d%d", 1, 2), "12");
    let min = -9223372036854775807 - 1;
    var dec: u8[>..] = [];
    format_int(dec, min);
    check(fmt::format("%d", min), dec);

    let n8:  i8  = -1;
    let n16: i16 = -2;
    let n32: i32 = 42;
    check(fmt::format("%d", n8), "-1");
    check(fmt::format("%d", n16), "-2");
    check(fmt::format("%d", n32), "42");
    check(fmt::format("%x", n8), "ffffffffffffffff");
    check(fmt::format("%u", -1), "18446744073709551615");
    check(fmt::format("%x", -1), "ffffffffffffffff");
    var minx: u8[>..] = [];
    format_uint(minx, min as! u64, 16);
    check(fmt::format("%x", min), minx);

    let b:    u8  = 255;
    let u32v: u32 = 32;
    let all:  u64 = 18446744073709551615;
    check(fmt::format("%d", b), "255");
    check(fmt::format("%x", b), "ff");
    check(fmt::format("%u", u32v), "32");
    check(fmt::format("%x", 255), "ff");
    check(fmt::format("%d", all), "18446744073709551615");
    check(fmt::format("%x", all), "ffffffffffffffff");
    check(fmt::format("%u", 0), "0");

    check(fmt::format("%f", 0.1), flt(0.1, 6));
    check(fmt::format("%.2f", 1.25), flt(1.25, 2));
    check(fmt::format("%.0f", 1.25), flt(1.25, 0));
    check(fmt::format("%.1f", -0.5), flt(-0.5, 1));
    let nz: f64 = -0.0;
    check(fmt::format("%f", nz), flt(nz, 6));
    let q: f32 = 0.5;
    check(fmt::format("%f", q), flt(q, 6));
    let inf = 1.0 / 0.0;
    check(fmt::format("%f", inf), flt(inf, 6));
    check(fmt::format("%.2f", -inf), flt(-inf, 2));
    let nan = 0.0 / 0.0;
    check(fmt::format("%f", nan), flt(nan, 6));

    check(fmt::format("%s-%d-%x-%.2f", "ab", 7, 255, 1.25), "ab-7-ff-1.25");
    check(fmt::format("%d%d%d%d%d%d%d%d", 1, 2, 3, 4, 5, 6, 7, 8), "12345678");

    var line: u8[>..] = [];
    line.append("pre ");
    fmt::format_to(line, "%s n=%d", "post", -2);
    check(line, "pre post n=-2");

    // The builtin still concatenates. A pattern is fmt::format.
    var plain: u8[>..] = [];
    format(plain, "x=", 3);
    check(plain, "x=3");

    print("ok");
}
