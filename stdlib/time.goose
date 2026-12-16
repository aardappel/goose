// UTC calendar arithmetic and RFC 3339 text (docs/stdlib.md).
// Day conversions use Howard Hinnant's March-based Gregorian calendar:
// https://howardhinnant.github.io/date_algorithms.html

namespace time;

import std;

fn time_detail::is_leap(y: i64) -> bool {
    return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
}

// Number of days in a Gregorian month, or 0 for an invalid month.
fn days_in_month(y: i64, m: i64) -> i64 {
    if m < 1 || m > 12 { return 0; }
    if m == 2 { return if time_detail::is_leap(y) { 29 } else { 28 }; }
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

// Day of the week for day z (0 = Sunday .. 6 = Saturday; day 0 is Thursday).
// Taking % 7 before adding 4 avoids overflow across the full i64 range.
fn weekday(z: i64) -> i64 {
    return (z % 7 + 4) % 7;
}

// 1-based ordinal day of the year (1..366) for a valid Gregorian date.
fn day_of_year(y: i64, m: i64, d: i64) -> i64 {
    if !date_ok(y, m, d) { abort("time: invalid civil date"); }
    let before: i64[12] = [0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334];
    return before[m - 1] + d + (if m > 2 && time_detail::is_leap(y) { 1 } else { 0 });
}

// The formatter and parser use the same four-digit UTC year range.
fn time_detail::formattable(t: i64) -> bool {
    return t >= -62167219200 && t <= 253402300799;
}

// Values handed to digit by format_time and format_time_ns are all in 0..9.
fn time_detail::digit(n: i64) -> u8 { return '0' + n as u8; }

// Append YYYY-MM-DDTHH:MM:SSZ for whole Unix seconds in years 0000-9999.
fn format_time(out: u8[>..]&, t: i64) {
    if !time_detail::formattable(t) { abort("time: timestamp out of range"); }
    let y, m, d = civil_from_days(div_euclid(t, 86400));
    let second = t % 86400;
    let h = second / 3600;
    let minute = second / 60 % 60;
    let sec = second % 60;
    // This is always twenty bytes; grow the builder once.
    let text: u8[20] = [
        time_detail::digit(y / 1000), time_detail::digit(y / 100 % 10), time_detail::digit(y / 10 % 10), time_detail::digit(y % 10), '-',
        time_detail::digit(m / 10), time_detail::digit(m % 10), '-', time_detail::digit(d / 10), time_detail::digit(d % 10), 'T',
        time_detail::digit(h / 10), time_detail::digit(h % 10), ':', time_detail::digit(minute / 10), time_detail::digit(minute % 10), ':',
        time_detail::digit(sec / 10), time_detail::digit(sec % 10), 'Z',
    ];
    out.append(text);
}

// Append YYYY-MM-DDTHH:MM:SS.nnnnnnnnnZ for Unix nanoseconds.
// Every i64 value falls in UTC years 1677-2262, so this never aborts.
fn format_time_ns(out: u8[>..]&, ns: i64) {
    let t = div_euclid(ns, 1000000000);
    let frac = ns % 1000000000;
    let y, m, d = civil_from_days(div_euclid(t, 86400));
    let second = t % 86400;
    let h = second / 3600;
    let minute = second / 60 % 60;
    let sec = second % 60;
    // This is always thirty bytes; grow the builder once.
    let text: u8[30] = [
        time_detail::digit(y / 1000), time_detail::digit(y / 100 % 10), time_detail::digit(y / 10 % 10), time_detail::digit(y % 10), '-',
        time_detail::digit(m / 10), time_detail::digit(m % 10), '-', time_detail::digit(d / 10), time_detail::digit(d % 10), 'T',
        time_detail::digit(h / 10), time_detail::digit(h % 10), ':', time_detail::digit(minute / 10), time_detail::digit(minute % 10), ':',
        time_detail::digit(sec / 10), time_detail::digit(sec % 10), '.',
        time_detail::digit(frac / 100000000), time_detail::digit(frac / 10000000 % 10), time_detail::digit(frac / 1000000 % 10),
        time_detail::digit(frac / 100000 % 10), time_detail::digit(frac / 10000 % 10), time_detail::digit(frac / 1000 % 10),
        time_detail::digit(frac / 100 % 10), time_detail::digit(frac / 10 % 10), time_detail::digit(frac % 10), 'Z',
    ];
    out.append(text);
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

// Shared RFC 3339 parser returning whole UTC seconds in years 0000-9999,
// subsecond nanoseconds (0..999999999, truncated past 9 digits), and ok.
fn time_detail::parse_rfc3339(s: const u8[:]) -> i64, i64, bool {
    if s.len < 20 || s[4] != '-' || s[7] != '-' ||
       (s[10] != 'T' && s[10] != 't' && s[10] != ' ') || s[13] != ':' || s[16] != ':' {
        return 0, 0, false;
    }
    let y = read_four(s[..4]);
    let m = read_two(s[5..7]);
    let d = read_two(s[8..10]);
    let h = read_two(s[11..13]);
    let minute = read_two(s[14..16]);
    let sec = read_two(s[17..19]);
    if y < 0 || !time::date_ok(y, m, d) || h < 0 || h > 23 ||
       minute < 0 || minute > 59 || sec < 0 || sec > 60 { return 0, 0, false; }
    var pos = 19;
    var frac: i64 = 0;
    if s[pos] == '.' {
        pos++;
        let start = pos;
        var scale: i64 = 100000000;
        while pos < s.len && ascii::is_digit(s[pos]) {
            if scale > 0 {
                frac += (s[pos] - '0') * scale;
                scale /= 10;
            }
            pos++;
        }
        if pos == start { return 0, 0, false; }
    }
    if pos >= s.len { return 0, 0, false; }
    let zone = s[pos];
    var offset = 0;
    if zone == 'Z' || zone == 'z' {
        if s.len - pos != 1 { return 0, 0, false; }
    } else {
        if (zone != '+' && zone != '-') || s.len - pos != 6 || s[pos + 3] != ':' {
            return 0, 0, false;
        }
        let hours = read_two(s[pos + 1..pos + 3]);
        let minutes = read_two(s[pos + 4..]);
        if hours < 0 || hours > 23 || minutes < 0 || minutes > 59 { return 0, 0, false; }
        offset = hours * 3600 + minutes * 60;
        if zone == '-' { offset = -offset; }
    }
    let t = time::days_from_civil(y, m, d) * 86400 + h * 3600 + minute * 60 + min(sec, 59) - offset;
    if !formattable(t) { return 0, 0, false; }
    if sec == 60 {
        if t % 86400 != 86399 { return 0, 0, false; }
        let _, month, day = time::civil_from_days(div_euclid(t, 86400));
        if !((month == 6 && day == 30) || (month == 12 && day == 31)) {
            return 0, 0, false;
        }
    }
    return t, frac, true;
}

// Parse RFC 3339 to whole Unix seconds, accepting offsets and dropping
// fractional seconds. A possible leap second (June 30 / December 31 in
// UTC) maps to the preceding :59; no table of historical leaps is needed.
fn parse_time(s: const u8[:]) -> i64, bool {
    let t, _, ok = time_detail::parse_rfc3339(s);
    if !ok { return 0, false; }
    return t, true;
}

// Parse RFC 3339 to Unix nanoseconds, accepting offsets and fractional
// seconds (truncated past 9 digits). Rejects instants outside i64 nanoseconds
// (1677-09-21T00:12:43.145224192Z through 2262-04-11T23:47:16.854775807Z).
fn parse_time_ns(s: const u8[:]) -> i64, bool {
    let t, frac, ok = time_detail::parse_rfc3339(s);
    if !ok { return 0, false; }
    if t < -9223372037 || t > 9223372036 { return 0, false; }
    if t == -9223372037 {
        if frac < 145224192 { return 0, false; }
        return -9223372036 * 1000000000 + (frac - 1000000000), true;
    }
    if t == 9223372036 && frac > 854775807 { return 0, false; }
    return t * 1000000000 + frac, true;
}
