// par-test
// A `par for` whose body reads the count of an array that the function
// forking it has just grown (§11.3): a global's, a local's, one reached
// through a reference parameter, and one a nested function captured. The
// forking function holds such a count in a local of its own while it pushes,
// and the body, another function in C, reads it from the array's header, so
// the fork is a point at which the header has to be current, as a call is.

import std;

struct Rec { name: u8[8], vals: i64[4] }

var table: Rec[>..] = [];
var marks: i64[>..] = [];

fn from_global(out: f64[:]) {
    for k in 3 { table.push(Rec { name: "rec     ", vals: [k, k + 1, k + 2, k + 3] }); }
    par for i in out.len { out[i] = table[i % table.len].vals[1] + table.len * 0.5; }
}

fn from_local(out: i64[:], n: i64) {
    var xs: i64[>..] = [];
    for k in n { xs.push(k * k); }
    par for i in out.len { out[i] = xs[i % xs.len] + xs.len; }
}

fn through_reference(out: distinct i64[:], log: i64[>..]&) {
    for k in 5 { log.push(k + 10); }
    par for i in out.len { out[i] = log[(i * 3) % log.len] * log.len; }
}

fn in_nested(out: i64[:]) {
    var ys: i64[>..] = [];
    fn grow_and_fork() {
        for k in 7 { ys.push(k + 1); }
        par for i in out.len { out[i] = ys[i % ys.len] - ys.len; }
    }
    grow_and_fork();
}

// One push and the fork after it, with nothing between them that would
// have written the count back.
var seen: Rec[>..] = [];

fn straight() -> i64 {
    seen.push(Rec { name: "one     ", vals: [1, 2, 3, 4] });
    var out: i64[4] = [0; 4];
    par for i in 4 { out[i] = seen[i % seen.len].vals[1] + i; }
    var s = 0;
    for v in out { s += v; }
    return s;
}

fn count_marks(out: i64[:]) -> i64 {
    for k in 6 { marks.push(k); }
    var n = 0;
    par for i in out.len { n += marks.len + out[i] * 0; }
    return n;
}

fn main() {
    var fs: f64[>..] = [];
    fs.resize(7, 0.0);
    from_global(fs);
    print(fs);
    var out: i64[>..] = [];
    out.resize(9, 0);
    from_local(out, 4);
    print(out);
    var log: i64[>..] = [1, 2];
    through_reference(out, log);
    print(out);
    in_nested(out);
    print(out);
    print(count_marks(out));
    print(straight());
}
