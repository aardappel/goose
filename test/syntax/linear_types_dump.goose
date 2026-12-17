// parse-only: the `linear` qualifier and `trusted fn`
// (docs/design/ownership.md) print back as written. `linear` binds as `const`
// does, to the first reference or slice built on the base type, and comes
// before it; both are names everywhere else.
struct Node { v: i64, next: linear Node?, kids: linear Node[:] }
struct Window { id: u64 }
type Handle = Node&;
type Run = linear u8[:];
type RunHandle = linear (u8[:])&;

trusted fn make(n: Node&) -> linear Node& { return n; }
export trusted fn noop() {}
trusted inline fn alias(n: Node&) -> linear Handle { return n; }
trusted checkfree fn checked(n: Node&) -> linear Node? { return n; }
trusted recursive fn again(n: i64) -> i64 { if n == 0 { 0 } else { again(n - 1) } }

fn takes(h: linear Node&, w: linear Window, raw: linear u64, s: linear const u8[:],
         hs: (linear Node&)[>..<]&, o: linear Node?, r: Run) {}

fn linear(x: i64) -> i64 { x + 1 }
fn trusted(x: i64) -> i64 { linear(x) }

fn main() {
    let linear = 3;
    let trusted = linear;
    print(trusted);
}
