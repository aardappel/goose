// Optional indices in short-circuit expressions and SIMD lanes.
var nodes: i32[>..] = [];
type Id = u32 in nodes;
type Link = u32 in? nodes;

fn count(xs: Link[:]) -> i64 {
    var n = 0;
    for x in xs {
        if x && nodes[x] > 0 { n++; }
    }
    for x in xs {
        if !x || nodes[x] < 0 { n += 10; }
    }
    return n;
}

fn lanes(xs: Link[:], dst: i64[:]) {
    simd for i in xs.len {
        let m = xs[i];
        dst[i] = if m { nodes[m] } else { -1 };
    }
    simd for i in xs.len {
        if xs[i] == null { dst[i] += 100; }
        if null != xs[i] { dst[i] += 10; }
    }
}

fn main() {
    nodes.push(7);
    // Full vectors and a tail. Index zero and null have opposite truth values.
    var xs: Link[35] = [null; 35];
    for i in 18 { xs[i * 2] = 0 as Id; }
    print(count(xs));
    var dst: i64[35] = [0; 35];
    lanes(xs, dst);
    for x, i in dst { assert(x == (if i % 2 == 0 { 17 } else { 99 })); }
    print(dst[0], " ", dst[1], " ", dst[34]);
}
