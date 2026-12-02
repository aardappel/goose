import std;

struct Entry { key: i64, count: i64 }

fn hash_key(k: i64) -> u64 {
    var h = (k as! u64) * 11400714819323198485;
    return h ^ (h >> 32);
}

fn count_distinct(keys: i64[:]) -> i64, i64 {
    let nslots = max(16, next_pow2(keys.len * 2));
    let mask = (nslots - 1) as u64;
    var slots: Entry[>..] = [];
    push_n(slots, Entry { key: 0, count: 0 }, nslots);
    var distinct = 0;
    for k in keys {
        var idx = hash_key(k) & mask;
        loop {
            if slots[idx].count == 0 { // bce:elide
                slots[idx].key = k; // bce:elide
                slots[idx].count = 1; // bce:elide
                distinct += 1;
                break;
            }
            if slots[idx].key == k { // bce:elide
                slots[idx].count = slots[idx].count + 1; // bce:elide
                break;
            }
            idx = (idx + 1) & mask;
        }
    }
    var weighted = 0;
    for &s in slots {
        if s.count > 0 { weighted += s.key * s.count; }
    }
    return distinct, weighted;
}

fn sum_u64_loop(xs: i64[:]) -> i64 {
    var total = 0;
    var i: u64 = 0;
    while i < xs.len as u64 {
        total += xs[i]; // bce:elide
        i += 1;
    }
    return total;
}

fn clamp_and_slice_tail(xs: i64[:], v: i64) -> i64, i64 {
    var clamped = 0;
    if xs.len >= 4 {
        let a = clamp(v, 0, xs.len - 1);
        let b = min(max(v + 200, 0), xs.len - 1);
        let c = max(0, min(2, xs.len - 1));
        clamped = xs[a] + xs[b] + xs[c]; // bce:elide
    }
    var tails = 0;
    var i = 0;
    while i < xs.len {
        let tail = xs[i..]; // bce:elide
        tails += tail[0] + xs[i..][0]; // bce:elide
        i += 1;
    }
    return clamped, tails;
}

fn unbounded_u64_kept(xs: i64[:], raw: u64, run: bool) -> i64 {
    var bad: u64 = 0;
    if run { bad = 0xFFFFFFFFFFFFFFFF; }
    var out = 0;
    if run {
        out += xs[raw]; // bce:keep
        out += xs[bad]; // bce:keep
    }
    return out;
}

fn main() {
    let keys = [10, 25, 10, 42, 25, 99];
    let d, w = count_distinct(keys);
    print(d, " ", w);

    var xs: i64[..8] = [3, 1, 4, 1, 5, 9];
    print(sum_u64_loop(xs));

    let cl, tl = clamp_and_slice_tail(xs, -5);
    print(cl, " ", tl);

    let fixed: i64[5] = [10, 20, 30, 40, 50];
    print(fixed["hello".len - 1]); // bce:elide

    print(unbounded_u64_kept(xs, 99, xs.len == 999));
}
