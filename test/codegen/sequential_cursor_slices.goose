// Slicing sequential arrays and slices (§3.10): any upper bound, and a lower
// bound of 0 or of the index of a `for` over the same sequence, whose cursor
// is that element's address. A scan captures the suffix at a run's first
// element and hands on a prefix of it.
struct Event { t: i64, text: u8[varint] }
struct Para { words: u8[][] }

fn ts(s: const Event[:]) -> i64[>..] {
    var r: i64[>..] = [];
    for e in s { r.push(e.t); }
    return r;
}

// A contiguous run: every match extends it by the adjacent element.
fn in_range(log: const Event[:], lo: i64, hi: i64) -> const Event[:] {
    var from = log[..0];
    var n = 0;
    for e, i in log {
        if e.t >= lo && e.t <= hi {
            if n == 0 { from = log[i..]; }   // bce:elide
            n += 1;
        }
    }
    return from[..n];                        // bce:keep
}

// From the first match through the last, the elements between included.
fn first_to_last(log: const Event[:], lo: i64, hi: i64, step: i64) -> const Event[:] {
    var from = log[..0];
    var fi = -1;
    var n = 0;
    for e, i in log {
        if e.t >= lo && e.t <= hi && e.t % step == 0 {
            if fi < 0 { from = log[i..]; fi = i; }
            n = i - fi + 1;
        }
    }
    return from[..n];
}

// The first run of long words in a slice parameter.
fn long_run(ws: u8[][:]) -> u8[][:] {
    var from = ws;
    var n = 0;
    for w, i in ws {
        if w.len >= 4 { if n == 0 { from = ws[i..]; } n += 1; }
        else if n > 0 { break; }
    }
    return from[..n];
}

// A suffix returned straight from the loop, through a reference parameter.
fn tail_from(log: Event[>..]&, t: i64) -> Event[:] {
    for e, i in log { if e.t == t { return log[i..]; } }
    return log[..0];
}

// An assert relates the count to the captured suffix, which a checkfree
// function needs: nothing else shows n <= from.len.
checkfree fn run_len(log: const Event[:], lo: i64) -> i64 {
    var from = log[..0];
    var n = 0;
    for e, i in log {
        if e.t >= lo { if n == 0 { from = log[i..]; } n += 1; }
    }
    assert(n <= from.len);
    return from[..n].len;
}

var glog: Event[] = [Event { t: 7, text: "a" }, Event { t: 8, text: "bb" },
                     Event { t: 9, text: "c" }];

fn main() {
    var log: Event[>..] = [];
    for i in 10 { log.push(Event { t: i * 30, text: str("event ", i) }); }
    print(ts(in_range(log, 100, 200)));           // [120, 150, 180]
    print(ts(in_range(log, 1000, 2000)));         // []
    print(ts(first_to_last(log, 100, 200, 60)));  // [120, 150, 180]
    print(ts(first_to_last(log, 0, 300, 90)));    // [0 .. 270]

    // Prefixes, by count and from the end, and a lower bound of 0.
    print(ts(log[..3]), ts(log[..^7]), ts(log[..0]), ts(log[0..2]), ts(log[..^0]).len);
    print(ts(log[..][..2]), ts(log[..5][..^4]));

    // Splitting at the current element, and the elements around it.
    for e, i in log {
        if e.t == 150 {
            print(ts(log[..i]));
            print(ts(log[i..]));
            print(ts(log[i..i + 2]), ts(log[i..^3]), ts(log[i..i]));
        }
    }

    // Nested loops over the same sequence: each index slices at its own
    // loop's cursor.
    var small: Event[>..] = [];
    for i in 4 { small.push(Event { t: i, text: str("s", i) }); }
    for e, i in small {
        for f, j in small {
            if j == i + 1 { print(ts(small[i..]), ts(small[j..]), ts(small[i..j + 1])); }
        }
    }
    // Over two sequences: an upper bound may come from anywhere.
    for e, i in small {
        for f, j in log { if j == 1 && i == 2 { print(ts(small[i..]), ts(log[j..j + i])); } }
    }

    // The fields of a loop's binder, and a slice parameter.
    var doc: Para[>..] = [];
    doc.push(Para { words: ["the", "quick", "brown", "fox"] });
    doc.push(Para { words: ["jumps", "over"] });
    for p in doc {
        print(long_run(p.words));
        for w, i in p.words { if w.len == 5 { print(p.words[i..]); } }
    }

    // A global, a const view and a write through a returned suffix.
    for e, i in glog { if i == 1 { print(ts(glog[i..])); } }
    let s = tail_from(log, 240);
    for e in s { e.t += 1; }
    print(ts(log[..]));
    print(run_len(log, 200));

    // A defer in the loop's body runs while its index is current.
    for e, i in small { defer { print("defer ", ts(small[i..])); } }

    // Pushes during the scan: the suffix holds the elements present when it
    // was made, as any slice of a grow-only array does.
    var from = small[..0];
    for e, i in small {
        if e.t == 2 { from = small[i..]; }
        if small.len < 7 { small.push(Event { t: small.len, text: "pushed" }); }
    }
    print(small.len, " ", ts(from));
}
