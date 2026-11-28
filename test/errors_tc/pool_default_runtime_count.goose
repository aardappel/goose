// xfail: accepts-invalid
// error: function make can fall off the end without returning value(s)
// A count of zero allocates nothing and evaluates no default, so make can fall through (§5.4).
fn finish() -> i64 { return 42 from make; }
struct Item { n: i64 = finish() }

fn make(n: i64) -> i64 {
    reusable[] var pool: Item[>..] = [];
    pool.alloc_slice(n);
}

fn main() { print(make(0)); }
