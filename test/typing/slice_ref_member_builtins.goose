// Tests slice-reference transparency across .move_from, .range_index,
// .realloc_slice and .free_slice, plus self-relative named results and
// block/early-block/match value expressions.

struct Pair {
    vals: i64[],
    pick: i64&<u32>?,
}

fn make_pair(flag: bool, a: i64, b: i64) -> Pair {
    var p = Pair { vals: [a, b], pick: null };
    p.pick .= &p.vals[0];
    if flag {
        p.pick .= &p.vals[1];
        return p;
    }
    p
}

fn use_slice_ref(arr: i64[>..]&, sref: i64[:]&) -> i64 {
    arr.range_index(sref)
}

fn copy_from_ref(dst: i64[:], sref: i64[:]&) {
    dst.move_from(sref);
}

fn pool_ops() -> i64 {
    reusable[] var pool: i64[>..] = [];
    let s0 = pool.alloc_slice(2);
    s0[0] = 10;
    s0[1] = 20;
    var runs: i64[:][>..] = [];
    runs.push(s0);
    runs[0] = pool.realloc_slice(&runs[0], 3);
    runs[0][2] = 30;
    let r = &runs[0];
    let idx = pool.range_index(r);
    let sum = runs[0][0] + runs[0][1] + runs[0][2] + idx;
    pool.free_slice(r);
    sum
}

fn block_and_match_vals(x: i64) -> i64 {
    let a = {
        let t = x + 1;
        t * 2
    };
    let b = block {
        if x < 0 { break 99; }
        a + 3
    };
    let c = match x {
        0 => { b + 1 },
        _ => b + 2,
    };
    c
}

fn main() {
    var data: i64[>..] = [5, 6, 7, 8];
    var sub = data[1..3];
    let idx = use_slice_ref(data, sub);
    var out: i64[2] = [0, 0];
    copy_from_ref(out[..], sub);
    let p = make_pair(true, out[0], out[1]);
    let pk .= p.pick;
    let picked = if pk { pk } else { 0 };
    print(idx, " ", out[0], " ", out[1], " ", picked, " ", pool_ops(), " ", block_and_match_vals(4));
}
