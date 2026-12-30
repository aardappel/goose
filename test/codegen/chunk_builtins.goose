// chunk(k, n) and chunk_at(bounds, k) (§3.3): contiguous runs of an array
// or slice, as slices rooted at it. Runs of distinct k are disjoint and
// together cover the receiver; chunk's lengths differ by at most one, the
// longer runs first.

fn show_chunks(xs: const i64[:], n: i64) {
    var out: u8[>..] = [];
    for k in n {
        let part = xs.chunk(k, n);
        format(out, "[", part.len, "]");
        for v in part { format(out, " ", v); }
        format(out, " |");
    }
    print(out);
}

fn main() {
    var a: i64[>..] = [];
    for i in 10 { a.push(i * i); }
    show_chunks(a, 3);              // 4 3 3
    show_chunks(a, 10);             // one each
    show_chunks(a, 12);             // two empty runs at the end
    show_chunks(a[2..5], 2);        // of a slice: 2 1
    show_chunks(a, 1);
    // Writes go through to the receiver.
    for k in 2 {
        let part = a.chunk(k, 2);
        for &v in part { v += 1000 * (k + 1); }
    }
    print(a);
    // A fixed array and a limited one.
    var f: u8[7] = [1, 2, 3, 4, 5, 6, 7];
    let mid = f.chunk(1, 3);
    print(mid.len, " ", mid[0], " ", mid[1]);
    var lim: i32[..8] = [10, 20, 30];
    print(lim.chunk(2, 3));
    // chunk_at: a partition from a bounds array, which may have empty runs.
    let bounds: i64[] = [0, 4, 4, 7, 10];
    for k in bounds.len - 1 {
        let part = a.chunk_at(bounds, k);
        print(k, ": ", part);
    }
    var sum = 0;
    for k in bounds.len - 1 { for v in a.chunk_at(bounds, k) { sum += v; } }
    var total = 0;
    for v in a { total += v; }
    print(sum == total);
    // The bounds as a slice of a growable array of the caller's.
    var bs: i64[>..] = [];
    bs.push(1);
    bs.push(9);
    print(a.chunk_at(bs, 0).len);
}
