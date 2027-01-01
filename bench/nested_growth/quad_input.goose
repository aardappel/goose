// The points the quad_* programs index, and the rectangles they count points
// in. A node covers a square of side 1 << bits at (x, y); one with more than
// LEAF points is split into its four quarters, the empty ones left out.

import rng;

let N = 400000;                           // points
let QUERIES = 20000;
let BITS = 20;
let LEAF = 8;
let REPS = 15;

struct Pt { x: i32, y: i32 }
struct Rect { x0: i32, y0: i32, x1: i32, y1: i32 }

fn inside(p: Pt, r: Rect) -> bool { p.x >= r.x0 && p.x < r.x1 && p.y >= r.y0 && p.y < r.y1 }

// Whether the square at (x, y) of side `side` and r have a point in common.
fn overlaps(x: i32, y: i32, side: i32, r: Rect&) -> bool {
    x < r.x1 && r.x0 < x + side && y < r.y1 && r.y0 < y + side
}

fn make_points(out: Pt[>..]&) {
    var r: u64 = 88172645463325252;
    for i in N {
        r = xs_next(r);
        out.push(Pt { x: xs_mod(r, 1 << BITS) as! i32, y: xs_mod(r >> 24, 1 << BITS) as! i32 });
    }
}

fn make_queries(out: Rect[>..]&) {
    var r: u64 = 99172645463325255;
    for i in QUERIES {
        r = xs_next(r);
        let x = xs_mod(r, 1 << BITS) as! i32;
        let y = xs_mod(r >> 24, 1 << BITS) as! i32;
        let side = 1000 + xs_mod(r >> 44, 20000) as! i32;
        out.push(Rect { x0: x, y0: y, x1: x + side, y1: y + side });
    }
}

// Moves the points with coordinate below `at` to the front, on the axis
// `vertical` names; how many there are.
fn partition(ps: Pt[:], at: i32, vertical: bool) -> i64 {
    var n = 0;
    for i in ps.len {
        let p = ps[i];
        if (if vertical { p.y } else { p.x }) < at { ps[i] = ps[n]; ps[n] = p; n++; }
    }
    return n;
}

// The runs of points of the four quarters of a square: where each ends.
fn quarter(ps: Pt[:], x: i32, y: i32, half: i32) -> i64[4] {
    let mid = partition(ps, y + half, true);
    let low = partition(ps[..mid], x + half, false);
    let high = partition(ps[mid..], x + half, false);
    return [low, mid, mid + high, ps.len];
}
