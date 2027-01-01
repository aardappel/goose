// The quadtree of quad_nested.goose with a node's quarters as four fields, an
// empty one a node of its own kind (spec 3.4).

import std;
import timing;
import quad_input;

enum Quad {
    Empty,
    Leaf { x: i32, y: i32, bits: u8, pts: Pt[u8] },
    Split { x: i32, y: i32, bits: u8, a: Quad.., b: Quad.., c: Quad.., d: Quad.. },
}

recursive fn build_quad(ps: Pt[:], x: i32, y: i32, bits: i64) -> Quad.. {
    if ps.len == 0 { return Quad.Empty; }
    if ps.len <= LEAF || bits == 0 { return Quad.Leaf { x: x, y: y, bits: bits as! u8, pts: ps }; }
    let half = (1 << (bits - 1)) as! i32;
    let ends = quarter(ps, x, y, half);
    return Quad.Split {
        x: x, y: y, bits: bits as! u8,
        a: build_quad(ps[..ends[0]], x, y, bits - 1),
        b: build_quad(ps[ends[0]..ends[1]], x + half, y, bits - 1),
        c: build_quad(ps[ends[1]..ends[2]], x, y + half, bits - 1),
        d: build_quad(ps[ends[2]..], x + half, y + half, bits - 1),
    };
}

recursive fn count(n: Quad..&, r: Rect&) -> i64 {
    match n {
        Empty => { return 0; },
        Leaf &l => {
            var c = 0;
            if overlaps(l.x, l.y, (1 << l.bits) as! i32, r) { for p in l.pts { if inside(p, r) { c++; } } }
            return c;
        },
        Split &s => {
            if !overlaps(s.x, s.y, (1 << s.bits) as! i32, r) { return 0; }
            return count(s.a, r) + count(s.b, r) + count(s.c, r) + count(s.d, r);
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
