// UTC calendar arithmetic and timestamp text (docs/stdlib.md).
// Day conversions use Howard Hinnant's March-based Gregorian calendar:
// https://howardhinnant.github.io/date_algorithms.html

namespace time;

import std;

// Number of days in a Gregorian month, or 0 for an invalid month.
fn days_in_month(y: i64, m: i64) -> i64 {
    if m < 1 || m > 12 { return 0; }
    if m == 2 {
        return if y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) { 29 } else { 28 };
    }
    return if m == 4 || m == 6 || m == 9 || m == 11 { 30 } else { 31 };
}

// Whether the fields form a valid Gregorian date.
fn date_ok(y: i64, m: i64, d: i64) -> bool {
    return d >= 1 && d <= days_in_month(y, m);
}

// Day 0 is 1970-01-01. Civil years include zero and negative years.
// Goose's % is Euclidean, so these hold before 1970 as after it. At the
// far ends of i64 they overflow, as any i64 arithmetic does.
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    if !date_ok(y, m, d) { abort("time: invalid civil date"); }
    let ym = if m <= 2 { y - 1 } else { y };
    let yoe = ym % 400;
    let doy = (153 * (if m > 2 { m - 3 } else { m + 9 }) + 2) / 5 + d - 1;
    return div_euclid(ym, 400) * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

fn civil_from_days(z: i64) -> i64, i64, i64 {
    let zm = z + 719468;
    let doe = zm % 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let m = if mp < 10 { mp + 3 } else { mp - 9 };
    return div_euclid(zm, 146097) * 400 + yoe + (if m <= 2 { 1 } else { 0 }), m,
           doy - (153 * mp + 2) / 5 + 1;
}

// year, month, day, hour, minute, second. The second-of-day uses Euclidean
// remainder, so a negative timestamp lands on the previous day the same way
// format_time does. Extreme values can overflow, as civil_from_days can.
fn time_to_parts(t: i64) -> i64, i64, i64, i64, i64, i64 {
    let y, m, d = civil_from_days(div_euclid(t, 86400));
    let second = t % 86400;
    return y, m, d, second / 3600, second / 60 % 60, second % 60;
}

// The formatter and parser use the same four-digit UTC year range.
fn time_detail::formattable(t: i64) -> bool {
    return t >= -62167219200 && t <= 253402300799;
}

// Values handed to digit by the formatters are all in 0..9.
fn time_detail::digit(n: i64) -> u8 { return '0' + n as u8; }

// Floor to a whole Unix second. `as!` truncates toward zero, which for a
// negative fraction is the next second; step back so the second that
// contains the instant is the one that is formatted. Non-finite values
// and magnitudes that do not fit in i64 abort.
fn time_detail::whole_seconds(seconds: f64) -> i64 {
    if seconds != seconds || seconds >= 9223372036854775808.0 ||
       seconds < -9223372036854775808.0 {
        abort("time: timestamp out of range");
    }
    let trunc = seconds as! i64;
    if seconds < 0.0 && trunc != seconds { return trunc - 1; }
    return trunc;
}

fn time_to_parts(seconds: f64) -> i64, i64, i64, i64, i64, i64 {
    return time_to_parts(time_detail::whole_seconds(seconds));
}

fn time_detail::append_2(out: u8[>..]&, n: i64) {
    out.push(digit(n / 10));
    out.push(digit(n % 10));
}

fn time_detail::append_4(out: u8[>..]&, n: i64) {
    out.push(digit(n / 1000));
    out.push(digit(n / 100 % 10));
    out.push(digit(n / 10 % 10));
    out.push(digit(n % 10));
}

// The pattern `format_time` uses when the caller does not pass one: UTC,
// four-digit year, with `T` and `Z`. Same text as `format_time(out, t)`.
let ISO_8601 = "%Y-%m-%dT%H:%M:%SZ";

// `%Y` `%m` `%d` `%H` `%M` `%S`, and `%%` for a percent sign. Anything else
// after `%` is a mistake. The names `iso` and `rfc3339` are the fixed pattern.
fn time_detail::write_format(out: u8[>..]&, t: i64, fmt: const u8[:]) {
    if fmt == "iso" || fmt == "rfc3339" { write_pattern(out, t, time::ISO_8601); }
    else { write_pattern(out, t, fmt); }
}

fn time_detail::write_pattern(out: u8[>..]&, t: i64, fmt: const u8[:]) {
    if !formattable(t) { abort("time: timestamp out of range"); }
    let y, m, d, h, minute, sec = time::time_to_parts(t);
    var i = 0;
    while i < fmt.len {
        let c = fmt[i];
        if c != '%' {
            out.push(c);
            i++;
            continue;
        }
        if i + 1 == fmt.len { abort("time: bad format"); }
        let spec = fmt[i + 1];
        if spec == '%' { out.push('%'); }
        else if spec == 'Y' { append_4(out, y); }
        else if spec == 'm' { append_2(out, m); }
        else if spec == 'd' { append_2(out, d); }
        else if spec == 'H' { append_2(out, h); }
        else if spec == 'M' { append_2(out, minute); }
        else if spec == 'S' { append_2(out, sec); }
        else { abort("time: bad format"); }
        i += 2;
    }
}

// Append YYYY-MM-DDTHH:MM:SSZ for whole Unix seconds in years 0000-9999.
fn format_time(out: u8[>..]&, t: i64) {
    if !time_detail::formattable(t) { abort("time: timestamp out of range"); }
    let y, m, d, h, minute, sec = time_to_parts(t);
    // This is always twenty bytes; grow the builder once.
    let text: u8[20] = [
        time_detail::digit(y / 1000), time_detail::digit(y / 100 % 10), time_detail::digit(y / 10 % 10), time_detail::digit(y % 10), '-',
        time_detail::digit(m / 10), time_detail::digit(m % 10), '-', time_detail::digit(d / 10), time_detail::digit(d % 10), 'T',
        time_detail::digit(h / 10), time_detail::digit(h % 10), ':', time_detail::digit(minute / 10), time_detail::digit(minute % 10), ':',
        time_detail::digit(sec / 10), time_detail::digit(sec % 10), 'Z',
    ];
    out.append(text);
}

// Append `fmt` for whole Unix seconds. Years outside 0000-9999 abort, as
// does a specifier other than the six fields and `%%`.
fn format_time(out: u8[>..]&, t: i64, fmt: const u8[:]) {
    time_detail::write_format(out, t, fmt);
}

// `seconds` is floored to a whole UTC second, then written with `fmt`.
fn format_time(out: u8[>..]&, seconds: f64, fmt: const u8[:] = ISO_8601) {
    time_detail::write_format(out, time_detail::whole_seconds(seconds), fmt);
}

// A fresh string. Omitting `fmt` writes ISO-8601 (`YYYY-MM-DDTHH:MM:SSZ`).
fn format_time(seconds: f64, fmt: const u8[:] = ISO_8601) -> u8[>..] {
    var out: u8[>..] = [];
    format_time(out, seconds, fmt);
    return out;
}

// The caller checks the field's width. Subtracting '0' in u8 also
// rejects bytes below '0' because unsigned subtraction wraps.
fn time_detail::read_two(s: const u8[:]) -> i64 {
    let a = s[0] - '0';
    let b = s[1] - '0';
    if a > 9 || b > 9 { return -1; }
    return a * 10 + b;
}

fn time_detail::read_four(s: const u8[:]) -> i64 {
    let hi = read_two(s[..2]);
    let lo = read_two(s[2..]);
    if hi < 0 || lo < 0 { return -1; }
    return hi * 100 + lo;
}

// Parse a timestamp to whole Unix seconds. RFC 3339 with `Z` or a numeric
// offset is accepted, and so is the same text with the zone left off, which
// is read as UTC (`YYYY-MM-DDTHH:MM:SS` or `YYYY-MM-DD HH:MM:SS`). Fractional
// seconds are dropped. A possible leap second (June 30 / December 31 in
// UTC) maps to the preceding :59; no table of historical leaps is needed.
fn parse_time(s: const u8[:]) -> i64, bool {
    if s.len < 19 || s[4] != '-' || s[7] != '-' ||
       (s[10] != 'T' && s[10] != 't' && s[10] != ' ') || s[13] != ':' || s[16] != ':' {
        return 0, false;
    }
    let y = time_detail::read_four(s[..4]);
    let m = time_detail::read_two(s[5..7]);
    let d = time_detail::read_two(s[8..10]);
    let h = time_detail::read_two(s[11..13]);
    let minute = time_detail::read_two(s[14..16]);
    let sec = time_detail::read_two(s[17..19]);
    if y < 0 || !date_ok(y, m, d) || h < 0 || h > 23 ||
       minute < 0 || minute > 59 || sec < 0 || sec > 60 { return 0, false; }
    var pos = 19;
    if pos < s.len && s[pos] == '.' {
        pos++;
        let start = pos;
        while pos < s.len && ascii::is_digit(s[pos]) { pos++; }
        if pos == start { return 0, false; }
    }
    var offset = 0;
    if pos < s.len {
        let zone = s[pos];
        if zone == 'Z' || zone == 'z' {
            if s.len - pos != 1 { return 0, false; }
        } else {
            if (zone != '+' && zone != '-') || s.len - pos != 6 || s[pos + 3] != ':' {
                return 0, false;
            }
            let hours = time_detail::read_two(s[pos + 1..pos + 3]);
            let minutes = time_detail::read_two(s[pos + 4..]);
            if hours < 0 || hours > 23 || minutes < 0 || minutes > 59 { return 0, false; }
            offset = hours * 3600 + minutes * 60;
            if zone == '-' { offset = -offset; }
        }
    }
    let t = days_from_civil(y, m, d) * 86400 + h * 3600 + minute * 60 + min(sec, 59) - offset;
    if !time_detail::formattable(t) { return 0, false; }
    if sec == 60 {
        if t % 86400 != 86399 { return 0, false; }
        let _, month, day = civil_from_days(div_euclid(t, 86400));
        if !((month == 6 && day == 30) || (month == 12 && day == 31)) {
            return 0, false;
        }
    }
    return t, true;
}
