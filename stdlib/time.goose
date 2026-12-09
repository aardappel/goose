// UTC calendar arithmetic and RFC 3339 text (docs/stdlib.md).
// Day conversions use Howard Hinnant's March-based Gregorian calendar:
// https://howardhinnant.github.io/date_algorithms.html

namespace time;

import std;

fn days_in_month(y: i64, m: i64) -> i64 {
    if m == 2 {
        return if y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) { 29 } else { 28 };
    }
    return if m == 4 || m == 6 || m == 9 || m == 11 { 30 } else { 31 };
}

fn date_ok(y: i64, m: i64, d: i64) -> bool {
    return m >= 1 && m <= 12 && d >= 1 && d <= days_in_month(y, m);
}

// Day 0 is 1970-01-01. Civil years include zero and negative years.
// Split into 400-year eras before shifting the epoch so even dates near
// the limits of i64 days do not overflow an intermediate.
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    if !date_ok(y, m, d) { abort("time: invalid civil date"); }
    let march_year = y % 400 - (if m <= 2 { 1 } else { 0 });
    let era = div_euclid(y, 400) + div_euclid(march_year, 400);
    let year_of_era = march_year % 400;
    let month = if m > 2 { m - 3 } else { m + 9 };
    let day_of_year = (153 * month + 2) / 5 + d - 1;
    let shifted = 365 * year_of_era + year_of_era / 4 - year_of_era / 100 + day_of_year - 719468;
    let unix_era = era + div_euclid(shifted, 146097);
    let day = shifted % 146097;
    let lo = -9223372036854775807 - 1;
    let hi = 9223372036854775807;
    let first = div_euclid(lo, 146097);
    let last = div_euclid(hi, 146097);
    if unix_era < first || (unix_era == first && day < lo % 146097) ||
       unix_era > last || (unix_era == last && day > hi % 146097) {
        abort("time: civil date out of range");
    }
    // The product of the negative floor quotient may be below i64's minimum.
    if unix_era < 0 { return (unix_era + 1) * 146097 - (146097 - day); }
    return unix_era * 146097 + day;
}

fn civil_from_days(z: i64) -> i64, i64, i64 {
    let shifted = z % 146097 + 719468;
    let era = div_euclid(z, 146097) + shifted / 146097;
    let day_of_era = shifted % 146097;
    let year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let march_month = (5 * day_of_year + 2) / 153;
    let day = day_of_year - (153 * march_month + 2) / 5 + 1;
    let month = if march_month < 10 { march_month + 3 } else { march_month - 9 };
    let year = era * 400 + year_of_era + (if month <= 2 { 1 } else { 0 });
    return year, month, day;
}

// Append YYYY-MM-DDTHH:MM:SSZ for whole Unix seconds in years 0001-9999.
fn format_time(out: u8[>..]&, t: i64) {
    if t < -62135596800 || t > 253402300799 { abort("time: timestamp out of range"); }
    let y, m, d = civil_from_days(div_euclid(t, 86400));
    let second = t % 86400;
    format_int(out, y, 10, 4, '0');
    out.push('-');
    format_int(out, m, 10, 2, '0');
    out.push('-');
    format_int(out, d, 10, 2, '0');
    out.push('T');
    format_int(out, second / 3600, 10, 2, '0');
    out.push(':');
    format_int(out, second / 60 % 60, 10, 2, '0');
    out.push(':');
    format_int(out, second % 60, 10, 2, '0');
    out.push('Z');
}

// Fixed-width decimal fields: no sign, whitespace or other characters.
fn read_digits(s: const u8[:]) -> i64 {
    var n = 0;
    for c in s {
        if !ascii::is_digit(c) { return -1; }
        n = n * 10 + (c - '0');
    }
    return n;
}

// Parse RFC 3339 to whole Unix seconds, accepting offsets and dropping
// fractional seconds. A possible leap second (June 30 / December 31 in
// UTC) maps to the preceding :59; no table of historical leaps is needed.
fn parse_time(s: const u8[:]) -> i64, bool {
    if s.len < 20 || s[4] != '-' || s[7] != '-' ||
       (s[10] != 'T' && s[10] != 't') || s[13] != ':' || s[16] != ':' {
        return 0, false;
    }
    let y = read_digits(s[..4]);
    let m = read_digits(s[5..7]);
    let d = read_digits(s[8..10]);
    let h = read_digits(s[11..13]);
    let minute = read_digits(s[14..16]);
    let sec = read_digits(s[17..19]);
    if y < 1 || !date_ok(y, m, d) || h < 0 || h > 23 ||
       minute < 0 || minute > 59 || sec < 0 || sec > 60 { return 0, false; }
    var pos = 19;
    if s[pos] == '.' {
        pos++;
        let start = pos;
        while pos < s.len && ascii::is_digit(s[pos]) { pos++; }
        if pos == start { return 0, false; }
    }
    if pos >= s.len { return 0, false; }
    let zone = s[pos];
    var offset = 0;
    if zone == 'Z' || zone == 'z' {
        if s.len - pos != 1 { return 0, false; }
    } else {
        if (zone != '+' && zone != '-') || s.len - pos != 6 || s[pos + 3] != ':' {
            return 0, false;
        }
        let hours = read_digits(s[pos + 1..pos + 3]);
        let minutes = read_digits(s[pos + 4..]);
        if hours < 0 || hours > 23 || minutes < 0 || minutes > 59 { return 0, false; }
        offset = hours * 3600 + minutes * 60;
        if zone == '-' { offset = -offset; }
    }
    let t = days_from_civil(y, m, d) * 86400 + h * 3600 + minute * 60 + min(sec, 59) - offset;
    if t < -62135596800 || t > 253402300799 { return 0, false; }
    if sec == 60 {
        let _, month, day = civil_from_days(div_euclid(t, 86400));
        if t % 86400 != 86399 || !((month == 6 && day == 30) || (month == 12 && day == 31)) {
            return 0, false;
        }
    }
    return t, true;
}
