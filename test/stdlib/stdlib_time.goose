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
              "1970-01-01T00:00:00+01:00x", "1970-01-01T00:00:00Z "] { bad(s); }
    print("ok");
}
