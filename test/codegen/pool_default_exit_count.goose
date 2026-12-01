// An allocation adding no element evaluates no default, so the statement after it
// runs; one adding an element returns through the default (§§5.4, 7.9).
fn finish() -> i64 { return 42 from make; }
struct Item { n: i64 = finish() }

fn make(n: i64) -> i64 {
    reusable[] var pool: Item[>..] = [];
    pool.alloc_slice(n);
    return 7;
}

fn main() { print(make(0), " ", make(1)); }
