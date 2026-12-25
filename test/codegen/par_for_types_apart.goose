// par-test
// Storage is typed (§11.3): a slice leads to values of its element type,
// and two slices neither of whose element types holds a value of the
// other's are two arrays, with no `distinct` to say so. A loop that writes
// one may read the other at any index; so may one that reads a global of a
// type the written parameter could not be a view of; and a call hands two
// of its caller's parameters to a `distinct` one where their types keep
// them apart. Only a bytes_of view, the bytes of an array of any type, is
// not told apart by its type (test/errors_tc/par_for_byte_view_*.goose).

import std;

struct Ray { org: f32[3], dir: f32[3] }
struct Hit { t: f64, id: i32 }
struct Rec { name: u8[8], vals: i64[4] }

let WEIGHTS: f32[4] = [0.5, 0.25, 0.125, 0.125];

fn widen(out: i64[:], xs: const u8[:]) {
    assert(out.len == xs.len);
    par for i in out.len { out[i] = xs[(i + 1) % xs.len] * 3; }
}

fn convert(out: f32[:], xs: const i32[:]) {
    assert(out.len == xs.len);
    simd for i in out.len { out[i] = xs[(i + 1) % xs.len] * 0.5; }
}

// Structs with no member type in common that the other could hold: a Ray
// is f32s, a Hit an f64 and an i32.
fn trace(hits: Hit[:], rays: const Ray[:]) {
    assert(hits.len == rays.len);
    par for i in hits.len {
        let r = rays[(i + 1) % rays.len];
        hits[i].t = r.org[0] + r.dir[1];
        hits[i].id = i as! i32;
    }
}

// A global of f32s read while an `i32[:]` is written, and one of u8s and
// i64s read beside an `f32[:]`.
fn weigh(out: i32[:]) {
    simd for i in out.len { out[i] = (WEIGHTS[(i + 1) & 3] * 16.0) as i32; }
}

var table: Rec[>..] = [];

fn names(out: f32[:]) {
    assert(table.len > 0);
    par for i in out.len { out[i] = table[i % table.len].vals[1] * 0.25; }
}

// The caller's two parameters, of types that keep them apart, handed to a
// function one of whose parameters is `distinct`.
fn square_into(out: distinct f64[:], xs: const i32[:]) {
    assert(out.len == xs.len);
    par for i in out.len { out[i] = xs[(i + 1) % xs.len] * xs[i] * 1.0; }
}

fn squares(out: f64[:], xs: const i32[:]) { square_into(out, xs); }

fn main() {
    var bytes: u8[>..] = [1, 2, 3, 4, 5];
    var wide: i64[>..] = [0, 0, 0, 0, 0];
    widen(wide, bytes);
    print(wide);
    var is: i32[>..] = [3, 5, 7, 9];
    var fs: f32[>..] = [0.0, 0.0, 0.0, 0.0];
    convert(fs, is);
    print(fs);
    var rays: Ray[>..] = [];
    var hits: Hit[>..] = [];
    for i in 3 {
        rays.push(Ray { org: [i * 1.0, 0.0, 0.0], dir: [0.0, i * 0.5, 1.0] });
        hits.push(Hit { t: 0.0, id: -1 });
    }
    trace(hits, rays);
    for h in hits { print(h.t, " ", h.id); }
    weigh(is);
    print(is);
    table.push(Rec { name: "one     ", vals: [1, 2, 3, 4] });
    table.push(Rec { name: "two     ", vals: [5, 6, 7, 8] });
    names(fs);
    print(fs);
    var ds: f64[>..] = [0.0, 0.0, 0.0, 0.0];
    squares(ds, is);
    print(ds);
}
