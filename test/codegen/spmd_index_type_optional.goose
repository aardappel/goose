// Optional indices in short-circuit expressions, SIMD lanes and comparisons.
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

const table: u8[258] = [0; 258];
const nodes_fixed: u8[1] = [0];
type Small = u8 in table;
type Large = u16 in? table;

fn compare(i: Small, m: Large) {
    print(i == m, " ", m == i, " ", i != m, " ", m != i);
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
    compare(255 as Small, null);
    compare(1 as Small, 257 as Large);
    compare(1 as Small, 1 as Large);
    let m: u8 in? nodes_fixed = null;
    let wide = 0 as (u16 in nodes_fixed);
    print(wide == m, " ", m == wide);
}
