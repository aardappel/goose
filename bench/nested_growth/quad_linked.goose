// The quadtree of quad_nested.goose as a pool of nodes linked first child and
// next sibling, over the points sorted into the leaves' order.

import std;
import timing;
import quad_input;

struct Quad {
    next: Quad&<u32>?, first: Quad&<u32>?,
    x:    i32, y: i32, bits: i32,
    from: i32, to: i32,                   // The points it covers.
}

recursive fn build_quad(pool: Quad[>..]&, ps: Pt[:], from: i64, x: i32, y: i32, bits: i64) -> Quad& {
    let n .= pool.push(Quad { next: null, first: null, x: x, y: y, bits: bits as! i32,
                              from: from as! i32, to: (from + ps.len) as! i32 });
    if ps.len <= LEAF || bits == 0 { return n; }
    let half = (1 << (bits - 1)) as! i32;
    let ends = quarter(ps, x, y, half);
    var last: Quad? = null;
    var at = 0;
    for q in 4 {
        let run = ps[at..ends[q]];
        if run.len > 0 {
            let k .= build_quad(pool, run, from + at, x + (if q % 2 == 1 { half } else { 0 }),
                                y + (if q >= 2 { half } else { 0 }), bits - 1);
            if last { last.next .= k; } else { n.first .= k; }
            last .= k;
        }
        at = ends[q];
    }
    return n;
}

recursive fn count(n: Quad&, ps: Pt[:], r: Rect&) -> i64 {
    var c = 0;
    if !overlaps(n.x, n.y, (1 << n.bits) as! i32, r) { return c; }
    var k = n.first;
    if !k { for p in ps[n.from..n.to] { if inside(p, r) { c++; } } }
    while k { c += count(k, ps, r); k .= k.next; }
    return c;
}

fn main() {
    var pts: Pt[>..] = [];
    make_points(pts);
    var queries: Rect[>..] = [];
    make_queries(queries);
    phase("build", REPS) { r =>
        var work: Pt[>..]   = pts[..];
        var tree: Quad[>..] = [];
        build_quad(tree, work, 0, 0, 0, BITS);
        1
    };
    var work: Pt[>..]   = pts[..];
    var tree: Quad[>..] = [];
    let root .= build_quad(tree, work, 0, 0, 0, BITS);
    phase("query", REPS) { r =>
        var c = r - r;
        for q in queries { c += count(root, work, q); }
        c
    };
    print("bytes ", tree.to_bytes().len + work.to_bytes().len, " 0");
}
