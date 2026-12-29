// A `simd for` gives the function it ends up in a version per instruction
// set, picked at each call, with no `simd fn` anywhere (spec §11.3): a plain
// fn, the body of a `par for` around the loop, the function a block holding
// the loop is inlined into, a coro fn, a recursive fn, one whose loop adds up
// floats, and one whose loop is left to the C compiler to vectorize.
// Whichever version runs, the program prints what the plain loops print.

import std;

fn orbit(out: distinct i32[:], xs: const f32[:], limit: i32) {
    assert(out.len == xs.len);
    simd for i in out.len {
        let c = xs[i];
        var z = c;
        var k: i32 = 0;
        while k < limit && z * z <= 4.0 {
            z = z * z + c;
            k += 1;
        }
        out[i] = if z > 2.0 { k } else { -k };
    }
}

// The loop is in the function the threads run, which is not `grid`.
fn grid(out: i32[:], w: i64, h: i64, limit: i32) {
    assert(out.len == w * h);
    par for j in h {
        let row = out.chunk(j, h);
        let cy = j * 0.25 - 1.0;
        simd for i in w {
            let cx = i * 0.125 - 2.0;
            var zr = cx;
            var zi = cy;
            var k: i32 = 0;
            while k < limit && zr * zr + zi * zi <= 4.0 {
                let t = zr * zr - zi * zi + cx;
                zi = 2.0 * zr * zi + cy;
                zr = t;
                k += 1;
            }
            row[i] = k;
        }
    }
}

fn each_row<F: fn(f32[:])>(img: f32[:], w: i64) {
    for j in img.len / w { F(img[j * w..(j + 1) * w]); }
}

fn fade(img: f32[:], w: i64, gain: f32) {
    each_row(img, w) { row =>
        simd for &x, i in row { x = if i % 3 == 0 { x * gain } else { x - gain }; }
    }
}

coro fn scaled(xs: f32[:], gain: f32) yield f32 {
    simd for &x in xs { x = x * gain + 1.0; }
    for x in xs { yield x; }
}

recursive fn halves(xs: f32[:]) {
    if xs.len <= 9 {
        simd for &x in xs { x = if x > 8.0 { x * 0.5 } else { x }; }
        return;
    }
    halves(xs[..xs.len / 2]);
    halves(xs[xs.len / 2..]);
}

fn total(xs: const f32[:]) -> f32 {
    reduce var s: f32 = 0.0;
    simd for x in xs { s += x * 0.5; }
    return s;
}

// Left to the C compiler's vectorizer: a sum of lookups and little else.
recursive fn picked(xs: const i32[:], table: const i32[:]) -> i32 {
    if xs.len > 100 { return picked(xs[..100], table) + picked(xs[100..], table); }
    var s: i32 = 0;
    simd for x in xs { s += table[x & 7]; }
    return s;
}

fn main() {
    var xs: f32[>..] = [];
    var out: i32[>..] = [];
    for i in 173 { xs.push(i * 0.021 - 1.9); }
    out.resize(xs.len, 0);
    orbit(out, xs, 80);
    var s = 0;
    for v, i in out { s += v * (i + 1); }
    orbit(out, xs, 7);
    for v, i in out { s -= v * (i % 5); }
    print(s);

    var cells: i32[>..] = [];
    cells.resize(29 * 9, 0);
    grid(cells, 29, 9, 40);
    var g = 0;
    for v, i in cells { g += v * (i % 11 + 1); }
    grid(cells, 29, 9, 5);
    for v in cells { g += v; }
    print(g);

    var img: f32[>..] = [];
    for i in 85 { img.push(i * 0.5); }
    fade(img, 17, 2.0);
    fade(img, 5, 0.25);
    var c = scaled { img, 1.5 };
    var t: f32 = 0.0;
    loop {
        let v, more = resume(c);
        guard more else { break; }
        t += v;
    }
    halves(img);
    print(t, " ", img[0], " ", img[43], " ", img[84], " ", total(img), " ", total(xs), " ",
          picked(cells, out));
}
