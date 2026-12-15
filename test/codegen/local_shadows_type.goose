// all-levels
// Regression tests for issue #582: local variables and parameters must not
// collide in generated C with lazily emitted struct/enum/synthesized typedefs,
// globals, or internal prefixes.

struct d { x: i64 }

fn repro_582() -> i64 {
    let d = d { 1 };
    let e = d { 2 };
    return d.x + e.x;
}

struct late { v: i64 }

fn scalar_before_struct() -> i64 {
    let late = 10;
    let s = late { v: 20 };
    return late + s.v;
}

struct pstruct { a: i64 }

enum penum { A { x: i64 }, B }

fn param_shadows_types(pstruct: i64, penum: i64) -> i64 {
    let s = pstruct { a: pstruct + 1 };
    let e: penum = penum.A { x: penum + 2 };
    let ev = match e {
        A v => v.x,
        B => 0,
    };
    return s.a + ev;
}

struct box { val: i64 }

inline fn make_box<T>(x: T) -> i64 {
    let box = 5;
    let b = box { val: box + 1 };
    let _ = x;
    return b.val;
}

struct pair<T> { a: T, b: T }

inline fn make_pair<T>(v: T) -> pair<T> {
    let pair = 1;
    let _ = pair;
    return pair<T> { a: v, b: v };
}

fn synthesized_stems() -> i64 {
    let sl_d = 1;
    let a2_d = 2;
    let l2_d = 3;
    let r_d = 4;
    let o_d = 5;
    var arr: d[2]   = [d { 10 }, d { 20 }];
    var lim: d[..2] = [d { 30 }];
    let s: d[:] = arr[..];
    let r: d&   = arr[0];
    let o: d&?  = arr[1];
    let ov = if o { o.x } else { 0 };
    return sl_d + a2_d + l2_d + r_d + o_d + s[0].x + lim[0].x + r.x + ov;
}

var g_counter: i64 = 100;

fn local_gs_and_posix() -> i64 {
    let gs = 7;
    let strtol = 8;
    let tolower = 9;
    g_counter += gs;
    return g_counter + strtol + tolower;
}

struct item { n: i64 }

struct idx_t { n: i64 }

fn loop_binder_shadows() -> i64 {
    var arr: i64[8] = [1, 2, 3, 4, 5, 6, 7, 8];
    var sum: i64    = 0;
    for idx_t, item in arr {
        let a = item { n: item };
        let b = idx_t { n: idx_t };
        sum += a.n + b.n;
    }
    for item: u8 in 0..8 {
        let a = item { n: item };
        sum += a.n;
    }
    return sum;
}

struct s_gv_foo { v: i64 }

struct a_gv_foo { v: i64 }

struct b_gv_foo { v: i64 }

struct p0_foo { v: i64 }

struct p1_foo { v: i64 }

root struct SplitRoot { foo: i64, buf: i64[>..] }

root struct SplitRootOther { foo: i64, buf: i64[>..] }

fn split_root_shadow(s: SplitRoot&) -> i64 {
    let x = s_gv_foo { v: 11 };
    s.buf.push(s.foo + x.v);
    return s.buf[0];
}

// Multiple results keep both helpers out of line so both the forward
// declaration (decls=false) and definition (decls=true) flatten both root
// parameters with same-named scalar and resizable fields.
fn split_root_pair(a: SplitRoot&, b: SplitRootOther&) -> i64, i64 {
    let x = a_gv_foo { v: 1 };
    let y = b_gv_foo { v: 2 };
    let z = p0_foo { v: 3 };
    let w = p1_foo { v: 4 };
    a.buf.push(a.foo + x.v + z.v);
    b.buf.push(b.foo + y.v + w.v);
    return a.buf[a.buf.len - 1], b.buf[b.buf.len - 1];
}

fn split_root_same_pair(a: SplitRoot&, b: SplitRoot&) -> i64, i64 {
    a.buf.push(a.foo + 10);
    b.buf.push(b.foo + 20);
    return a.buf[a.buf.len - 1], b.buf[b.buf.len - 1];
}

struct ginit { k: i64 }

let g_from_block: i64 = {
    let ginit = ginit { k: 42 };
    let other = ginit { k: 8 };
    ginit.k + other.k
};

struct gs_pb_mypool { v: i64 }

struct PoolNode { next: PoolNode&<u32 in mypool>? }

reusable var mypool: PoolNode[>..] = [];

fn pool_base_shadow() -> i64 {
    let ai = mypool.alloc_index(PoolNode { next: null });
    let bi = mypool.alloc_index(PoolNode { next: mypool[ai] });
    let s = gs_pb_mypool { v: 13 };
    let has_next = if mypool[bi].next { 1 } else { 0 };
    return s.v + has_next;
}

enum node { Empty, Leaf { v: i64 } }

fn match_binder_shadows() -> i64 {
    let x: node = node.Leaf { v: 33 };
    return match x {
        Leaf node => {
            let other: node = default<node>();
            let extra = match other {
                Leaf _ => 100,
                Empty => 1,
            };
            node.v + extra
        },
        Empty => 0,
    };
}

fn main() {
    print(repro_582());
    print(scalar_before_struct());
    print(param_shadows_types(3, 4));
    let bx = box { val: make_box(0) };
    let pr = make_pair(bx.val);
    print(pr.a + pr.b);
    print(synthesized_stems());
    print(local_gs_and_posix());
    print(loop_binder_shadows());
    var sr = SplitRoot { foo: 5, buf: [] };
    print(split_root_shadow(sr));
    var sr_other = SplitRootOther { foo: 7, buf: [] };
    let p1, p2 = split_root_pair(sr, sr_other);
    print(p1 + p2);
    var sr2 = SplitRoot { foo: 9, buf: [] };
    let q1, q2 = split_root_same_pair(sr, sr2);
    print(q1 + q2);
    print(g_from_block);
    print(pool_base_shadow());
    print(match_binder_shadows());
}
