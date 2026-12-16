// runtime-debug: UTC times, calendar boundaries, numeric offsets,
// fractional seconds, and malformed RFC 3339 input.
import std;
import time;
import os;

fn check_format(t: i64, want: u8[:]) {
    var out: u8[>..] = [];
    out.append("[");
    time::format_time(out, t);
    out.push(']');
    if out != str("[", want, "]") { abort(str("format: ", out)); }
    let got, ok = time::parse_time(want);
    if !ok || got != t { abort(str("parse: ", want)); }
}

fn check_parse(s: u8[:], want: i64) {
    let t, ok = time::parse_time(s);
    if !ok || t != want { abort(str("parse: ", s, " -> ", t, ", ", ok)); }
    // Every successful parse, including offsets and leap seconds, can be
    // written back as canonical UTC text and parsed to the same instant.
    var out: u8[>..] = [];
    time::format_time(out, t);
    let back, back_ok = time::parse_time(out);
    if !back_ok || back != t { abort(str("round trip: ", s)); }
}

fn bad(s: u8[:]) {
    let t, ok = time::parse_time(s);
    if ok || t != 0 { abort(str("accepted: ", s)); }
    let ns, ns_ok = time::parse_time_ns(s);
    if ns_ok || ns != 0 { abort(str("accepted ns: ", s)); }
}

fn check_format_ns(ns: i64, want: u8[:]) {
    var out: u8[>..] = [];
    out.append("[");
    time::format_time_ns(out, ns);
    out.push(']');
    if out != str("[", want, "]") { abort(str("format_ns: ", out)); }
    let got, ok = time::parse_time_ns(want);
    if !ok || got != ns { abort(str("parse_ns: ", want)); }
    let sec, sec_ok = time::parse_time(want);
    if !sec_ok || sec != div_euclid(ns, 1000000000) {
        abort(str("parse_ns/sec mismatch: ", want));
    }
}

fn check_parse_ns(s: u8[:], want: i64) {
    let ns, ok = time::parse_time_ns(s);
    if !ok || ns != want { abort(str("parse_ns: ", s, " -> ", ns, ", ", ok)); }
    var out: u8[>..] = [];
    time::format_time_ns(out, ns);
    let back, back_ok = time::parse_time_ns(out);
    if !back_ok || back != ns { abort(str("round trip ns: ", s)); }
    let sec, sec_ok = time::parse_time(s);
    if !sec_ok || sec != div_euclid(ns, 1000000000) {
        abort(str("parse_time vs parse_time_ns: ", s));
    }
}

fn bad_ns(s: u8[:]) {
    let ns, ok = time::parse_time_ns(s);
    if ok || ns != 0 { abort(str("accepted ns: ", s)); }
}

fn check_date(y: i64, m: i64, d: i64, want: i64) {
    if time::days_from_civil(y, m, d) != want { abort("days_from_civil"); }
    let cy, cm, cd = time::civil_from_days(want);
    if cy != y || cm != m || cd != d { abort("civil_from_days"); }
}

fn main() {
    // Importing both modules leaves os's clock callable.
    let _ = time();
    check_format(0, "1970-01-01T00:00:00Z");
    check_format(-1, "1969-12-31T23:59:59Z");
    check_format(-86400, "1969-12-31T00:00:00Z");
    check_format(-86401, "1969-12-30T23:59:59Z");
    check_format(951782400, "2000-02-29T00:00:00Z");
    check_format(4107542400, "2100-03-01T00:00:00Z");
    check_format(-62167219200, "0000-01-01T00:00:00Z");
    check_format(-62162121600, "0000-02-29T00:00:00Z");
    check_format(-62135596800, "0001-01-01T00:00:00Z");
    check_format(253402300799, "9999-12-31T23:59:59Z");

    check_date(1970, 1, 1, 0);
    check_date(1969, 12, 31, -1);
    check_date(2000, 2, 29, 11016);
    check_date(1, 1, 1, -719162);
    check_date(0, 2, 29, -719469);
    check_date(-1, 3, 1, -719834);
    for z in [-9000000000000000000, -146097, -719469, -719468,
              0, 146097, 9000000000000000000] {
        let y, m, d = time::civil_from_days(z);
        if time::days_from_civil(y, m, d) != z { abort("day round trip"); }
    }

    // The public date validation helpers handle leap years and invalid months.
    for m, i in [31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31] {
        if time::days_in_month(2000, i + 1) != m ||
           !time::date_ok(2000, i + 1, m) || time::date_ok(2000, i + 1, m + 1) {
            abort("month length");
        }
    }
    if time::days_in_month(1900, 2) != 28 || time::days_in_month(0, 2) != 29 ||
       time::days_in_month(-400, 2) != 29 || time::days_in_month(-100, 2) != 28 ||
       time::days_in_month(2024, 0) != 0 || time::days_in_month(2024, 13) != 0 ||
       time::date_ok(2024, 0, 1) || time::date_ok(2024, 13, 1) ||
       time::date_ok(2024, 1, 0) || time::date_ok(1900, 2, 29) {
        abort("date validation");
    }

    check_parse("1970-01-01T01:30:00+01:30", 0);
    check_parse("1969-12-31T18:30:00-05:30", 0);
    check_parse("1970-01-01T23:59:00+23:59", 0);
    check_parse("1969-12-31T00:01:00-23:59", 0);
    check_parse("1970-01-01t00:00:00.123456789z", 0);
    check_parse("1970-01-01 00:00:00Z", 0);
    check_parse("1969-12-31T23:59:59.9Z", -1);
    check_parse("1970-01-01T00:00:00-00:00", 0);
    check_parse("0001-01-01T01:00:00+01:00", -62135596800);
    check_parse("9999-12-31T22:59:59-01:00", 253402300799);
    // Offsets that land exactly on the limits work; ones crossing them fail.
    check_parse("0000-01-01T00:01:00+00:01", -62167219200);
    check_parse("9999-12-31T23:58:59-00:01", 253402300799);
    check_parse("9999-12-31T22:59:60-01:00", 253402300799);
    bad("0000-01-01T00:00:00+00:01");
    bad("9999-12-31T23:59:59-00:01");
    bad("0000-01-01T00:59:60+01:00");
    check_parse("0001-01-01T00:00:00+00:01", -62135596860);
    check_parse("2016-12-31T23:59:60Z", 1483228799);
    check_parse("2017-01-01T00:59:60.1+01:00", 1483228799);
    check_parse("2016-12-31T18:29:60-05:30", 1483228799);
    check_parse("2015-06-30T23:59:60Z", 1435708799);

    for s in ["", "1970-01-01", "1970-01-01T00:00:00", "1970-01-01  00:00:00Z",
              "1970/01/01T00:00:00Z", "1970-01-01T00-00:00Z", "1970-01-01T00:00-00Z",
              "+970-01-01T00:00:00Z", "1970-+1-01T00:00:00Z", "1970-01- 1T00:00:00Z",
              "1970-01-01T-1:00:00Z", "1970-01-01T00:+1:00Z", "1970-01-01T00:00: 1Z",
              "0000-02-30T00:00:00Z", "1900-02-29T00:00:00Z", "2100-02-29T00:00:00Z",
              "2024-02-30T00:00:00Z", "2024-04-31T00:00:00Z", "2024-00-01T00:00:00Z",
              "2024-13-01T00:00:00Z", "2024-01-00T00:00:00Z", "2024-01-01T24:00:00Z",
              "2024-01-01T00:60:00Z", "2024-01-01T00:00:61Z",
              "2016-12-31T23:59:60+01:00", "2016-06-29T23:59:60Z", "2016-06-30T23:58:60Z",
              "1970-01-01T00:00:00.Z", "1970-01-01T00:00:00.1", "1970-01-01T00:00:00.1xZ",
              "1970-01-01T00:00:00+24:00", "1970-01-01T00:00:00-01:60",
              "1970-01-01T00:00:00+0a:00", "1970-01-01T00:00:00+0100",
              "1970-01-01T00:00:00+01:00x", "1970-01-01T00:00:00Z ",
              "1970-01-01T00:00:00..5Z", "1970-01-01T00:00:00.5.5Z",
              "1970-01-01T00:00:00.123456789", "1970-01-01T00:00:00.1234567890xZ"] { bad(s); }

    // Nanosecond formatting and parsing: epoch, pre-epoch, and i64 extremes.
    let i64_min: i64 = -9223372036854775807 - 1;
    let i64_max: i64 = 9223372036854775807;
    check_format_ns(0, "1970-01-01T00:00:00.000000000Z");
    check_format_ns(1, "1970-01-01T00:00:00.000000001Z");
    check_format_ns(999999999, "1970-01-01T00:00:00.999999999Z");
    check_format_ns(1000000000, "1970-01-01T00:00:01.000000000Z");
    check_format_ns(-1, "1969-12-31T23:59:59.999999999Z");
    check_format_ns(-500000000, "1969-12-31T23:59:59.500000000Z");
    check_format_ns(-999999999, "1969-12-31T23:59:59.000000001Z");
    check_format_ns(-1000000000, "1969-12-31T23:59:59.000000000Z");
    check_format_ns(-1000000001, "1969-12-31T23:59:58.999999999Z");
    check_format_ns(-86400000000000, "1969-12-31T00:00:00.000000000Z");
    check_format_ns(-86400000000001, "1969-12-30T23:59:59.999999999Z");
    check_format_ns(i64_min, "1677-09-21T00:12:43.145224192Z");
    check_format_ns(i64_min + 1, "1677-09-21T00:12:43.145224193Z");
    check_format_ns(-9223372036000000001, "1677-09-21T00:12:43.999999999Z");
    check_format_ns(-9223372036000000000, "1677-09-21T00:12:44.000000000Z");
    check_format_ns(9223372036000000000, "2262-04-11T23:47:16.000000000Z");
    check_format_ns(i64_max - 1, "2262-04-11T23:47:16.854775806Z");
    check_format_ns(i64_max, "2262-04-11T23:47:16.854775807Z");

    // Fractional digit counts (0..15), offsets, separators, and leap seconds.
    check_parse_ns("1970-01-01T00:00:00Z", 0);
    check_parse_ns("1970-01-01T00:00:00.5Z", 500000000);
    check_parse_ns("1970-01-01T00:00:00.05Z", 50000000);
    check_parse_ns("1970-01-01T00:00:00.001Z", 1000000);
    check_parse_ns("1970-01-01T00:00:00.123456Z", 123456000);
    check_parse_ns("1970-01-01T00:00:00.123456789Z", 123456789);
    check_parse_ns("1970-01-01T00:00:00.1234567899Z", 123456789);
    check_parse_ns("1970-01-01T00:00:00.123456789987Z", 123456789);
    check_parse_ns("1970-01-01T00:00:00.000000000999999Z", 0);
    check_parse_ns("1969-12-31T23:59:59.5Z", -500000000);
    check_parse_ns("1969-12-31T23:59:59.123456789999Z", -876543211);
    check_parse_ns("1970-01-01T00:59:59.25+01:00", -750000000);
    check_parse_ns("1969-12-31T23:00:00.25-01:00", 250000000);
    check_parse_ns("1970-01-01t01:30:00.000000001+01:30", 1);
    check_parse_ns("1970-01-01 00:00:00.123z", 123000000);
    check_parse_ns("1677-09-21T01:12:43.145224192+01:00", i64_min);
    check_parse_ns("1677-09-21T00:12:43.1452241929Z", i64_min);
    check_parse_ns("2262-04-11T22:47:16.854775807-01:00", i64_max);
    check_parse_ns("2262-04-11T23:47:16.8547758079Z", i64_max);
    check_parse_ns("2262-04-11T23:47:16Z", 9223372036000000000);
    check_parse_ns("2016-12-31T23:59:60Z", 1483228799000000000);
    check_parse_ns("2016-12-31T23:59:60.5Z", 1483228799500000000);
    check_parse_ns("2017-01-01T00:59:60.125+01:00", 1483228799125000000);
    check_parse_ns("2015-06-30T23:59:60.999999999Z", 1435708799999999999);

    // Valid RFC 3339 timestamps outside the i64 nanosecond range fail cleanly.
    for s in ["1677-09-21T00:12:43.145224191Z", "1677-09-21T01:12:43.145224191+01:00",
              "1677-09-21T00:12:43Z", "1677-09-21T00:12:42.999999999Z",
              "2262-04-11T23:47:16.854775808Z", "2262-04-11T22:47:16.854775808-01:00",
              "2262-04-11T23:47:17.000000000Z", "0000-01-01T00:00:00Z",
              "9999-12-31T23:59:59Z", "1677-06-30T23:59:60Z",
              "2262-06-30T23:59:60Z"] { bad_ns(s); }

    // Round-trip the live os::time_ns() wall clock through format/parse.
    let now_ns = time_ns();
    var now_text: u8[>..] = [];
    time::format_time_ns(now_text, now_ns);
    let parsed_now, parsed_now_ok = time::parse_time_ns(now_text);
    if now_text.len != 30 || !parsed_now_ok || parsed_now != now_ns {
        abort("os::time_ns round trip");
    }

    // Weekday: 0 = Sunday .. 6 = Saturday, including extreme i64 boundaries.
    if time::weekday(0) != 4 || time::weekday(-1) != 3 || time::weekday(-4) != 0 ||
       time::weekday(2) != 6 || time::weekday(3) != 0 ||
       time::weekday(time::days_from_civil(2000, 1, 1)) != 6 ||
       time::weekday(time::days_from_civil(2000, 2, 29)) != 2 ||
       time::weekday(time::days_from_civil(2026, 10, 24)) != 6 ||
       time::weekday(time::days_from_civil(1, 1, 1)) != 1 ||
       time::weekday(time::days_from_civil(0, 1, 1)) != 6 ||
       time::weekday(i64_max) != 4 || time::weekday(i64_max - 1) != 3 ||
       time::weekday(i64_max - 3) != 1 || time::weekday(i64_min) != 3 ||
       time::weekday(i64_min + 1) != 4 {
        abort("weekday");
    }
    var z = -14;
    while z < 14 {
        let w = time::weekday(z);
        if w < 0 || w > 6 || time::weekday(z + 1) != (w + 1) % 7 {
            abort("weekday cycle");
        }
        z++;
    }

    // Day of year: common, leap, century, zero, negative, and extreme years.
    if time::day_of_year(2023, 1, 1) != 1 || time::day_of_year(2023, 2, 28) != 59 ||
       time::day_of_year(2023, 3, 1) != 60 || time::day_of_year(2023, 12, 31) != 365 ||
       time::day_of_year(2024, 1, 1) != 1 || time::day_of_year(2024, 2, 29) != 60 ||
       time::day_of_year(2024, 3, 1) != 61 || time::day_of_year(2024, 12, 31) != 366 ||
       time::day_of_year(1900, 3, 1) != 60 || time::day_of_year(1900, 12, 31) != 365 ||
       time::day_of_year(2000, 2, 29) != 60 || time::day_of_year(2000, 12, 31) != 366 ||
       time::day_of_year(0, 2, 29) != 60 || time::day_of_year(0, 12, 31) != 366 ||
       time::day_of_year(-1, 3, 1) != 60 || time::day_of_year(-1, 12, 31) != 365 ||
       time::day_of_year(-100, 3, 1) != 60 || time::day_of_year(-400, 3, 1) != 61 ||
       time::day_of_year(-400, 12, 31) != 366 ||
       time::day_of_year(i64_min, 2, 29) != 60 || time::day_of_year(i64_min, 12, 31) != 366 ||
       time::day_of_year(i64_max, 3, 1) != 60 || time::day_of_year(i64_max, 12, 31) != 365 {
        abort("day_of_year");
    }
    for y in [-400, -100, 0, 1900, 2000, 2023, 2024] {
        let jan1 = time::days_from_civil(y, 1, 1);
        let dec31 = time::days_from_civil(y, 12, 31);
        var d = jan1;
        while d <= dec31 {
            let cy, cm, cd = time::civil_from_days(d);
            if cy != y || time::day_of_year(cy, cm, cd) != d - jan1 + 1 {
                abort("day_of_year full year");
            }
            d++;
        }
    }
    print("ok");
}
