// A quadtree built top down into one tape: a node holds its quarters, a leaf
// its points (spec 3.4). A query skips a quarter it does not meet by the
// size stored in front of the quarter's own children.

import std;
import timing;
import quad_input;

enum Quad {
    Leaf { x: i32, y: i32, bits: u8, pts: Pt[u8] },
    Split { x: i32, y: i32, bits: u8, kids: Quad..[u8] },
}

recursive fn build_quad(ps: Pt[:], x: i32, y: i32, bits: i64) -> Quad.. {
    if ps.len <= LEAF || bits == 0 { return Quad.Leaf { x: x, y: y, bits: bits as! u8, pts: ps }; }
    return Quad.Split { x: x, y: y, bits: bits as! u8, kids: quarters(ps, x, y, bits - 1) };
}

recursive fn quarters(ps: Pt[:], x: i32, y: i32, bits: i64) -> Quad..[>..] {
    var out: Quad..[>..] = [];
    let half = (1 << bits) as! i32;
    let ends = quarter(ps, x, y, half);
    var from = 0;
    for q in 4 {
        let run = ps[from..ends[q]];
        from = ends[q];
        if run.len > 0 {
            out.push(build_quad(run, x + (if q % 2 == 1 { half } else { 0 }),
                                y + (if q >= 2 { half } else { 0 }), bits));
        }
    }
    return out;
}

recursive fn count(n: Quad..&, r: Rect&) -> i64 {
    match n {
        Leaf &l => {
            var c = 0;
            if overlaps(l.x, l.y, (1 << l.bits) as! i32, r) { for p in l.pts { if inside(p, r) { c++; } } }
            return c;
        },
        Split &s => {
            var c = 0;
            if overlaps(s.x, s.y, (1 << s.bits) as! i32, r) { for k in s.kids { c += count(k, r); } }
            return c;
        },
    }
}

fn main() {
    var pts: Pt[>..] = [];
    make_points(pts);
    var queries: Rect[>..] = [];
    make_queries(queries);
    phase("build", REPS) { r =>
        var work: Pt[>..]     = pts[..];
        var tree: Quad..[>..] = [];
        tree.push(build_quad(work, 0, 0, BITS));
        tree.len
    };
    var work: Pt[>..]     = pts[..];
    var tree: Quad..[>..] = [];
    tree.push(build_quad(work, 0, 0, BITS));
    phase("query", REPS) { r =>
        var c = r - r;
        for n in tree { for q in queries { c += count(n, q); } }
        c
    };
    print("bytes ", tree.to_bytes().len, " 0");
}
