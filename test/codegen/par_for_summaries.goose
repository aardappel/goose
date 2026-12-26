// par-test
// What a marked loop's body may do through the functions it calls and the
// structures it reaches (§11.3): each of these is accepted, and gives the
// sequential loop's result on any number of threads.
import std;

root struct World {
    pos: f64[>..] = [],
    vel: f64[>..] = [],
    dt: f64 = 0.0,
    steps: i64 = 0
}

// Two fields of a root struct are two storages, and a plain field of it is
// neither: one is written at the index, the others read.
fn advance(w: World&) {
    par for i in w.pos.len { w.pos[i] = w.pos[i] + w.vel[i] * w.dt + w.steps; }
}

fn advance_local() -> f64 {
    var w = World { .. };
    for i in 64 {
        w.pos.push(i);
        w.vel.push(2.0);
    }
    w.dt = 0.5;
    w.steps = 3;
    par simd for i in w.pos.len { w.pos[i] = w.pos[i] + w.vel[i] * w.dt + w.steps; }
    var t = 0.0;
    for p in w.pos { t += p; }
    return t;
}

// Three marked loops: the innermost writes at its index into what an
// iteration of each loop around it owns.
fn cube() -> i64 {
    var g: i64[4][5][6] = [[[0; 4]; 5]; 6];
    par for j in 6 {
        par for k in 5 {
            simd for i in 4 { g[j][k][i] = j * 100 + k * 10 + i; }
        }
    }
    var t = 0;
    for &plane in g { for &row in plane { for x in row { t += x; } } }
    return t;
}

// A nested function's loop over the parameters of the function around it:
// one of them is distinct, as that function's own loop would need.
fn outer(out: distinct i64[:], xs: const i64[:]) {
    fn kernel() {
        par for i in out.len { out[i] = xs[(i + 1) % xs.len] + 1; }
    }
    kernel();
}

struct Job {
    input: const i64[:],
    result: i64
}

// A function handed the iteration's element writes the element; what the
// element holds read-only it reads.
fn run(j: Job&) {
    var t = 0;
    for v in j.input { t += v; }
    j.result = t;
}

struct Rec { a: i64, b: i64 }

// A reference a function returns into the element it was handed is the
// iteration's own still.
fn second(r: Rec&) -> i64& { return r.b; }

fn set(x: i64&, v: i64) { x = v; }

fn bump_all(recs: Rec[:]) {
    par for i in recs.len { set(second(recs[i]), recs[i].a * 2); }
}

struct View { s: i64[:] }

fn fill(v: View, x: i64) {
    for &e in v.s { e = x; }
}

// A holder of the iteration's own, over storage of its own.
fn local_holders() -> i64 {
    var t = 0;
    par for i in 40 {
        var buf: i64[8] = [0; 8];
        let v = View { s: buf };
        fill(v, i);
        for e in buf { t += e; }
    }
    return t;
}

// An array the outer body declares, at the outer index and then the inner.
fn tiles() -> i64 {
    var t = 0;
    par for j in 6 {
        var buf: i64[4][6] = [[0; 4]; 6];
        simd for i in 4 { buf[j][i] = j * 10 + i; }
        for x in buf[j] { t += x; }
    }
    return t;
}

struct Table { s: const i64[:] }

// Only the copy points into out. The two ordinary arguments may share.
fn copy_table(out: distinct i64[:], tables: Table[:], src: const i64[:]) {
    var tmp = tables[0];
    tmp.s = out;
    tables[0].s = src;
    par for &x, i in out { x = tables[0].s[(i + 1) % src.len]; }
    assert(tmp.s[0] == src[1]);
}

fn at(tb: Table, k: i64) -> i64 { return tb.s[k]; }

// A nested function hands a holder of the function around it on, to be
// read through: the body reads what it holds, and writes another array.
fn lookups() -> i64 {
    let src: i64[8] = [3, 1, 4, 1, 5, 9, 2, 6];
    var out: i64[8] = [0; 8];
    let tb = Table { s: src };
    fn get(k: i64) -> i64 { return at(tb, k); }
    par for i in 8 { out[i] = get((i + 3) % 8) * 10 + i; }
    var t = 0;
    for x in out { t += x; }
    return t;
}

// A function that forks, called for a global's initializer.
fn squares() -> i64 {
    var t = 0;
    par for i in 100 { t += i * i; }
    return t;
}

var SQUARES = squares();

let SUM = {
    var sum = 0;
    simd for i in 4 { sum += i; }
    sum
};

fn main() {
    assert(SUM == 6);
    var w = World { .. };
    for i in 64 {
        w.pos.push(i);
        w.vel.push(2.0);
    }
    w.dt = 0.5;
    w.steps = 3;
    advance(w);
    var t = 0.0;
    for p in w.pos { t += p; }
    print(t, " ", advance_local());
    print(cube());
    var a: i64[>..] = [1, 2, 3, 4, 5, 6, 7, 8];
    let b: i64[>..] = [10, 20, 30, 40, 50, 60, 70, 80];
    outer(a, b);
    print(a);
    var tables: Table[>..] = [];
    tables.push(Table { s: b });
    copy_table(a, tables, b);
    var jobs: Job[>..] = [];
    for i in 6 { jobs.push(Job { input: b[i..], result: 0 }); }
    par for i in jobs.len { run(jobs[i]); }
    for &j in jobs { print(j.result); }
    var recs: Rec[>..] = [];
    for i in 5 { recs.push(Rec { a: i + 1, b: 0 }); }
    bump_all(recs);
    for &r in recs { print(r.a, " ", r.b); }
    print(local_holders());
    print(tiles(), " ", lookups());
    print(SQUARES);
}
