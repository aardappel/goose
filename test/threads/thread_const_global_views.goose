// A view of a `const` global is a view of data no instance writes once the
// globals are initialized (§§1.2, 11.2), whether its initializer is spelled
// as static data, filled at startup, or computed by a call, and so is a view
// of a `const` global holding only views of static data.
const TEXT = "alpha beta";
const PARTS = [TEXT[0..5], TEXT[6..10]];
const FILL: i64[1000] = [7; 1000];
fn make() -> i64[] { [3, 4, 5] }
const MADE: i64[] = make();
const LIT = [10, 20];
const VIEWS:    const (const u8[:])[:] = PARTS;
const FILLED:   const i64[:]           = FILL;
const COMPUTED: const i64[:]           = MADE;
const LITS:     const i64[:]           = LIT;

thread_fn worker() { print(VIEWS[1], " ", FILLED[999], " ", COMPUTED[2], " ", LITS[1]); }

fn main() {
    thread_wait(thread_spawn(worker));
    print(VIEWS[0], " ", FILLED[0], " ", COMPUTED[0], " ", LITS[0]);
}
