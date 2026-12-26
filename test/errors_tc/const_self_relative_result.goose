// error: cannot assign through this path
// A self-relative reference that a call loads along a read-only path is
// read-only (§9.5), since it points within the value or array holding it.
struct Ring { v: i64, next: Ring&<u32> }
root struct Rings { all: Ring[>..] }

fn next(r: const Rings&) -> Ring& { return r.all[0].next; }
fn poke(r: const Rings&) {
    let n .= next(r);
    n.v = 9;
}

fn main() {
    var r = Rings { [] };
    r.all.push(Ring { v: 1, next: self });
    poke(r);
    print(r.all[0].v);
}
