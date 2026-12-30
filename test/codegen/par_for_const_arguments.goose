// par-test
// A function the iterations of a par for call may hand a captured root struct,
// growable array or large array on to a `const` parameter, which only reads it,
// and that takes no data stack at any optimization level (§11.3).
root struct Table { rows: i64[:], extra: i64[>..], scale: i64 }

var offsets: i64[>..] = [1000, 2000, 3000, 4000];

fn entry(t: const Table&, i: i64) -> i64 { return t.rows[i] * t.scale; }
fn last(xs: const i64[>..]&) -> i64 { return xs[xs.len - 1]; }
fn at(xs: const i64[>..]&, i: i64) -> i64 { return xs[i]; }
fn head(rows: const (i64[:][>..])&, i: i64) -> i64 { return rows[i % rows.len][0]; }
fn big_at(xs: const i64[1000]&, i: i64) -> i64 { return xs[i * 100]; }
fn apply<F: fn(const Table&) -> i64>(t: const Table&) -> i64 { return F(t); }
fn offset(i: i64) -> i64 { return at(offsets, i); }

fn main() {
    var rows: i64[>..]  = [1, 2, 3, 4];
    var more: i64[>..]  = [5, 6];
    var out:  i64[>..]  = [0, 0, 0, 0];
    var big:  i64[1000] = [7; 1000];
    big[300] = 8;
    var t = Table { rows[..], [10, 20, 30], 100 };
    var views: i64[:][>..] = [rows[..], more[..]];
    let o = out[..];
    fn whole(i: i64) -> i64 { return entry(t, i) + t.entry(0); }
    fn grown(i: i64) -> i64 { return last(more) + last(t.extra) + head(views, i); }
    fn large(i: i64) -> i64 { return big_at(big, i) + offset(i); }
    fn twice(i: i64) -> i64 {
        fn inner() -> i64 { return apply(t) { x => entry(x, i) + x.scale }; }
        return inner() + inner();
    }
    par for i in 4 { o[i] = whole(i); }
    print(out);
    par for i in 4 { o[i] = grown(i); }
    print(out);
    par for i in 4 { o[i] = large(i); }
    print(out);
    for round in 2 {
        par for i in 4 { o[i] = twice(i) + round; }
        print(out);
    }
}
