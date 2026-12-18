// Printf-style text (docs/stdlib.md). The builtin `format` concatenates
// values; this keeps the surrounding text in one pattern. Each count of
// values is an overload, up to eight: the language has no variadic parameter.

namespace fmt;

import std;

// Signed conversions widen to i64 first, so a negative %u or %x is the
// 64-bit two's complement (`as!`: that bit pattern is the point). %d keeps
// the sign. apply has already rejected a precision and an unknown letter.
fn fmt_detail::write_signed(out: u8[>..]&, spec: u8, v: i64) {
    if spec == 'd' { format_int(out, v); }
    else if spec == 'u' { format_uint(out, v as! u64); }
    else if spec == 'x' { format_uint(out, v as! u64, 16); }
    else if spec == 'f' { abort("fmt: %f expects a float"); }
    else if spec == 's' { abort("fmt: %s expects a string"); }
    else { abort("fmt: unknown conversion"); }
}

fn fmt_detail::write_unsigned(out: u8[>..]&, spec: u8, v: u64) {
    if spec == 'd' || spec == 'u' { format_uint(out, v); }
    else if spec == 'x' { format_uint(out, v, 16); }
    else if spec == 'f' { abort("fmt: %f expects a float"); }
    else if spec == 's' { abort("fmt: %s expects a string"); }
    else { abort("fmt: unknown conversion"); }
}

fn fmt_detail::write_float(out: u8[>..]&, spec: u8, prec: i64, v: f64) {
    if spec == 'f' {
        format_flt(out, v, if prec < 0 { 6 } else { prec });
        return;
    }
    if spec == 'd' { abort("fmt: %d expects an integer"); }
    if spec == 'u' { abort("fmt: %u expects an integer"); }
    if spec == 'x' { abort("fmt: %x expects an integer"); }
    if spec == 's' { abort("fmt: %s expects a string"); }
    abort("fmt: unknown conversion");
}

// prec is on every writer so the call site is one shape. Only %f reads it;
// apply rejects a precision on the other conversions before the call.
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: i8) { write_signed(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: i16) { write_signed(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: i32) { write_signed(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: i64) { write_signed(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: u8) { write_unsigned(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: u16) { write_unsigned(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: u32) { write_unsigned(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: u64) { write_unsigned(out, spec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: f32) { write_float(out, spec, prec, v); }
fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: f64) { write_float(out, spec, prec, v); }

fn fmt_detail::write(out: u8[>..]&, spec: u8, prec: i64, v: u8[:]) {
    if spec == 's' {
        out.append(v);
        return;
    }
    if spec == 'd' { abort("fmt: %d expects an integer"); }
    if spec == 'u' { abort("fmt: %u expects an integer"); }
    if spec == 'x' { abort("fmt: %x expects an integer"); }
    if spec == 'f' { abort("fmt: %f expects a float"); }
    abort("fmt: unknown conversion");
}

// Copy pat, and call F(spec, prec) for each conversion. prec is -1 when
// the pattern wrote none, which %f reads as six digits. %% is a percent
// sign and consumes no value.
fn fmt_detail::apply<F>(out: u8[>..]&, pat: const u8[:]) {
    var i = 0;
    while i < pat.len {
        if pat[i] != '%' {
            let start = i;
            while i < pat.len && pat[i] != '%' { i += 1; }
            out.append(pat[start..i]);
        } else {
            i += 1;
            if i >= pat.len { abort("fmt: trailing %"); }
            var prec = -1;
            if pat[i] == '.' {
                i += 1;
                if i >= pat.len || !ascii::is_digit(pat[i]) { abort("fmt: bad precision"); }
                prec = 0;
                var digits = 0;
                while i < pat.len && ascii::is_digit(pat[i]) {
                    digits += 1;
                    if digits > 3 { abort("fmt: bad precision"); }
                    prec = prec * 10 + pat[i] - '0';
                    i += 1;
                }
                if prec > 64 { abort("fmt: bad precision"); }
            }
            if i >= pat.len { abort("fmt: trailing %"); }
            let spec = pat[i];
            i += 1;
            if spec == '%' {
                if prec >= 0 { abort("fmt: bad precision"); }
                out.push('%');
            } else if spec != 'd' && spec != 'u' && spec != 'x' && spec != 's' && spec != 'f' {
                abort("fmt: unknown conversion");
            } else if prec >= 0 && spec != 'f' {
                abort("fmt: precision is only for %f");
            } else {
                F(spec, prec);
            }
        }
    }
}

fn format_to(out: u8[>..]&, pat: const u8[:]) {
    fmt_detail::apply(out, pat) { spec, prec => abort("fmt: too many conversions"); };
}

fn format_to(out: u8[>..]&, pat: const u8[:], a) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 1 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 2 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 3 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c, d) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else if k == 3 { fmt_detail::write(out, spec, prec, d); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 4 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c, d, e) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else if k == 3 { fmt_detail::write(out, spec, prec, d); }
        else if k == 4 { fmt_detail::write(out, spec, prec, e); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 5 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c, d, e, f) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else if k == 3 { fmt_detail::write(out, spec, prec, d); }
        else if k == 4 { fmt_detail::write(out, spec, prec, e); }
        else if k == 5 { fmt_detail::write(out, spec, prec, f); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 6 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c, d, e, f, g) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else if k == 3 { fmt_detail::write(out, spec, prec, d); }
        else if k == 4 { fmt_detail::write(out, spec, prec, e); }
        else if k == 5 { fmt_detail::write(out, spec, prec, f); }
        else if k == 6 { fmt_detail::write(out, spec, prec, g); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 7 { abort("fmt: too few conversions"); }
}

fn format_to(out: u8[>..]&, pat: const u8[:], a, b, c, d, e, f, g, h) {
    var k = 0;
    fmt_detail::apply(out, pat) { spec, prec =>
        if k == 0 { fmt_detail::write(out, spec, prec, a); }
        else if k == 1 { fmt_detail::write(out, spec, prec, b); }
        else if k == 2 { fmt_detail::write(out, spec, prec, c); }
        else if k == 3 { fmt_detail::write(out, spec, prec, d); }
        else if k == 4 { fmt_detail::write(out, spec, prec, e); }
        else if k == 5 { fmt_detail::write(out, spec, prec, f); }
        else if k == 6 { fmt_detail::write(out, spec, prec, g); }
        else if k == 7 { fmt_detail::write(out, spec, prec, h); }
        else { abort("fmt: too many conversions"); }
        k += 1;
    };
    if k != 8 { abort("fmt: too few conversions"); }
}

fn format(pat: const u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat);
    return out;
}

fn format(pat: const u8[:], a) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a);
    return out;
}

fn format(pat: const u8[:], a, b) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b);
    return out;
}

fn format(pat: const u8[:], a, b, c) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c);
    return out;
}

fn format(pat: const u8[:], a, b, c, d) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c, d);
    return out;
}

fn format(pat: const u8[:], a, b, c, d, e) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c, d, e);
    return out;
}

fn format(pat: const u8[:], a, b, c, d, e, f) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c, d, e, f);
    return out;
}

fn format(pat: const u8[:], a, b, c, d, e, f, g) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c, d, e, f, g);
    return out;
}

fn format(pat: const u8[:], a, b, c, d, e, f, g, h) -> u8[>..] {
    var out: u8[>..] = [];
    format_to(out, pat, a, b, c, d, e, f, g, h);
    return out;
}
