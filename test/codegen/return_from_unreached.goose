// A function nothing calls may return from one that nothing calls it within,
// itself or through what it calls: its callers are yet to be written.
import exception;
import std;

fn bail(message: const u8[:]) { exception::throw(str(message)); }
fn through(n: i64) -> i64 { if n > 3 { bail("too big"); } n }

fn search(xs: i64[:]) -> i64&? { return null; }
fn found(xs: i64[:]) { for x in xs { if x > 3 { return null from search; } }; }
fn list() -> i64[] { [1] }
fn finder(xs: i64[:]) -> i64 {
    found(xs);
    let n = if xs.len > 1 { xs.len } else { return [] from list; };
    n + 1
}
recursive fn down(n: i64) { if n > 0 { down(n - 1); } bail("bottom"); }
fn each_big<F>(xs: i64[:]) { for x in xs { if x > 3 { F(x); } } }
fn blocks(xs: i64[:]) { each_big(xs) { bail("block"); }; }

// Checked after the functions above, whose checks it cannot reuse.
export fn guarded(n: i64) -> i64 {
    var r = 0;
    fn body() { r = through(n); down(n); }
    exception::try<u8[]>(body) { e => print("caught ", e); };
    r
}

fn main() { print("main"); }
