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

// Split into a quotient and nonnegative remainder for a positive period.
// One division is enough: the truncating product always fits i64,
// even when the floor quotient times the period would underflow.
fn split_era(value: i64, period: i64) -> i64, i64 {
    let q = value / period;
    let r = value - q * period;
    if r < 0 { return q - 1, r + period; }
    return q, r;
}

// The March-based era and the day within that era for a valid civil date.
fn civil_era(y: i64, m: i64, d: i64) -> i64, i64 {
    let year_era, year_in_era = split_era(y, 400);
    let march_year = year_in_era - (if m <= 2 { 1 } else { 0 });
    let era = if march_year < 0 { year_era - 1 } else { year_era };
    let year_of_era = if march_year < 0 { 399 } else { march_year };
    let month = if m > 2 { m - 3 } else { m + 9 };
    let day_of_year = (153 * month + 2) / 5 + d - 1;
    return era, 365 * year_of_era + year_of_era / 4 - year_of_era / 100 + day_of_year;
}

// Day 0 is 1970-01-01. Civil years include zero and negative years.
// Split into 400-year eras before shifting the epoch so even dates near
// the limits of i64 days do not overflow an intermediate.
fn days_from_civil(y: i64, m: i64, d: i64) -> i64 {
    if !date_ok(y, m, d) { abort("time: invalid civil date"); }
    let era, day_of_era = civil_era(y, m, d);
    // Shift the epoch by whole eras and the remaining days, normalizing
    // the remainder without dividing again.
    var unix_era = era - 719468 / 146097;
    var day = day_of_era - 719468 % 146097;
    if day < 0 { unix_era--; day += 146097; }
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
    let unix_era, unix_day = split_era(z, 146097);
    var era = unix_era + 719468 / 146097;
    var day_of_era = unix_day + 719468 % 146097;
    if day_of_era >= 146097 { era++; day_of_era -= 146097; }
    let year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    let day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    let march_month = (5 * day_of_year + 2) / 153;
    let day = day_of_year - (153 * march_month + 2) / 5 + 1;
    let month = if march_month < 10 { march_month + 3 } else { march_month - 9 };
    let year = era * 400 + year_of_era + (if month <= 2 { 1 } else { 0 });
    return year, month, day;
}

// Values handed to digit by format_time are all in 0..9.
fn digit(n: i64) -> u8 { return '0' + n as u8; }

// Append YYYY-MM-DDTHH:MM:SSZ for whole Unix seconds in years 0000-9999.
fn format_time(out: u8[>..]&, t: i64) {
    if t < -62167219200 || t > 253402300799 { abort("time: timestamp out of range"); }
    let day, second = split_era(t, 86400);
    let y, m, d = civil_from_days(day);
    let h = second / 3600;
    let minute = second / 60 % 60;
    let sec = second % 60;
    // This is always twenty bytes; grow the builder once.
    let text: u8[20] = [
        digit(y / 1000), digit(y / 100 % 10), digit(y / 10 % 10), digit(y % 10), '-',
        digit(m / 10), digit(m % 10), '-', digit(d / 10), digit(d % 10), 'T',
        digit(h / 10), digit(h % 10), ':', digit(minute / 10), digit(minute % 10), ':',
        digit(sec / 10), digit(sec % 10), 'Z',
    ];
    out.append(text);
}

// The caller checks the field's width. Subtracting '0' in u8 also
// rejects bytes below '0' because unsigned subtraction wraps.
fn read_two(s: const u8[:]) -> i64 {
    let a = s[0] - '0';
    let b = s[1] - '0';
    if a > 9 || b > 9 { return -1; }
    return a * 10 + b;
}

fn read_four(s: const u8[:]) -> i64 {
    let hi = read_two(s[..2]);
    let lo = read_two(s[2..]);
    if hi < 0 || lo < 0 { return -1; }
    return hi * 100 + lo;
}

// Parse RFC 3339 to whole Unix seconds, accepting offsets and dropping
// fractional seconds. A possible leap second (June 30 / December 31 in
// UTC) maps to the preceding :59; no table of historical leaps is needed.
fn parse_time(s: const u8[:]) -> i64, bool {
    if s.len < 20 || s[4] != '-' || s[7] != '-' ||
       (s[10] != 'T' && s[10] != 't' && s[10] != ' ') || s[13] != ':' || s[16] != ':' {
        return 0, false;
    }
    let y = read_four(s[..4]);
    let m = read_two(s[5..7]);
    let d = read_two(s[8..10]);
    let h = read_two(s[11..13]);
    let minute = read_two(s[14..16]);
    let sec = read_two(s[17..19]);
    if y < 0 || !date_ok(y, m, d) || h < 0 || h > 23 ||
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
        let hours = read_two(s[pos + 1..pos + 3]);
        let minutes = read_two(s[pos + 4..]);
        if hours < 0 || hours > 23 || minutes < 0 || minutes > 59 { return 0, false; }
        offset = hours * 3600 + minutes * 60;
        if zone == '-' { offset = -offset; }
    }
    // The parsed year is in 0..9999 and the date was checked above.
    let era, day = civil_era(y, m, d);
    let t = (era * 146097 + day - 719468) * 86400 + h * 3600 + minute * 60 + min(sec, 59) - offset;
    if sec == 60 {
        let z, second = split_era(t, 86400);
        if second != 86399 { return 0, false; }
        let _, month, day = civil_from_days(z);
        if !((month == 6 && day == 30) || (month == 12 && day == 31)) {
            return 0, false;
        }
    }
    return t, true;
}
