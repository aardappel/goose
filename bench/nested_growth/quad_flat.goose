// The quadtree of quad_nested.goose as one array of nodes in depth-first
// order, each with the index just past its subtree, over the points sorted
// into the leaves' order. A query is one loop that jumps over what it does
// not meet.

import std;
import timing;
import quad_input;

struct Quad { x: i32, y: i32, bits: i32, from: i32, to: i32, skip: i32, leaf: bool }

recursive fn build_quad(pool: Quad[>..]&, ps: Pt[:], from: i64, x: i32, y: i32, bits: i64) {
    let at = pool.len;
    let leaf = ps.len <= LEAF || bits == 0;
    pool.push(Quad { x: x, y: y, bits: bits as! i32, from: from as! i32,
                     to: (from + ps.len) as! i32, skip: 0, leaf: leaf });
    if !leaf {
        let half = (1 << (bits - 1)) as! i32;
        let ends = quarter(ps, x, y, half);
        var start = 0;
        for q in 4 {
            let run = ps[start..ends[q]];
            if run.len > 0 {
                build_quad(pool, run, from + start, x + (if q % 2 == 1 { half } else { 0 }),
                           y + (if q >= 2 { half } else { 0 }), bits - 1);
            }
            start = ends[q];
        }
    }
    pool[at].skip = pool.len as! i32;
}

fn count(tree: Quad[:], ps: Pt[:], r: Rect&) -> i64 {
    var c = 0;
    var i = 0;
    while i < tree.len {
        let n = tree[i];
        if !overlaps(n.x, n.y, (1 << n.bits) as! i32, r) { i = n.skip; continue; }
        if n.leaf { for p in ps[n.from..n.to] { if inside(p, r) { c++; } } }
        i++;
    }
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
    build_quad(tree, work, 0, 0, 0, BITS);
    phase("query", REPS) { r =>
        var c = r - r;
        for q in queries { c += count(tree, work, q); }
        c
    };
    print("bytes ", tree.to_bytes().len + work.to_bytes().len, " 0");
}
