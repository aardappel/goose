// Dates. `time()` is seconds since 1970-01-01 UTC; the `time` module turns
// that number into calendar fields and text, and reads the text back.
// Years follow the Gregorian rule, so 2000-02-29 is a real day and
// 1900-02-29 is not. A numeric offset is applied on the way in; the text
// written back is UTC. `local_offset_s()` is what makes the clock line local.
//
// Build and run (from this directory):
//   goose -o format_time.c 37_format_time.goose && cl format_time.c && format_time

import os;
import time;

fn main() {
    // The clock changes every run, so it goes to stderr and the lines below
    // stay fixed. format_time prints UTC fields; the offset makes them local.
    var now: u8[>..] = [];
    now.append("now ");
    time::format_time(now, time() + local_offset_s(), "%Y-%m-%d %H:%M:%S");
    now.push('\n');
    write_stderr(now);

    // A fresh string. No format means ISO-8601, the same text the builder
    // form appends. `%` names a field; everything else is copied.
    print(time::format_time(0.0));
    print(time::format_time(0.0, "%Y-%m-%d %H:%M:%S"));

    // 2000 is a leap year (divisible by 400). 1900 is not (divisible by
    // 100, but not by 400), so February has 28 days and the 29th is refused.
    let leap = time::days_from_civil(2000, 2, 29) * 86400;
    var leap_text: u8[>..] = [];
    time::format_time(leap_text, leap, "%Y-%m-%d");
    print(leap_text, " ", time::date_ok(2000, 2, 29));
    print(time::days_in_month(1900, 2), " ", time::date_ok(1900, 2, 29));

    // +02:30 is two and a half hours ahead of UTC, so 14:30 there is 12:00 Z.
    let shifted, ok = time::parse_time("2026-10-24T14:30:00+02:30");
    if !ok { abort("offset"); }
    var utc: u8[>..] = [];
    time::format_time(utc, shifted);
    print(utc);

    // No zone means the fields are already UTC. The builder form appends,
    // so a log line can grow around the timestamp.
    let logged, lok = time::parse_time("2026-12-18 15:30:00");
    if !lok { abort("plain"); }
    var line: u8[>..] = [];
    line.append("log ");
    time::format_time(line, logged, "%Y-%m-%d %H:%M:%S");
    print(line);

    // A fraction before the epoch belongs to the previous second.
    print(time::format_time(-1.2, "%Y-%m-%d %H:%M:%S"));
    let y, m, d, h, minute, sec = time::time_to_parts(logged);
    print(y, " ", m, " ", d, " ", h, " ", minute, " ", sec);

    // A day that does not exist is a failed parse, not an abort.
    let bad, bok = time::parse_time("2026-02-31 00:00:00");
    print(bad, " ", bok);
}
