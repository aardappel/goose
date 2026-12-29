// error: t may alias total, which the iterations of this par for write
// A reduction's variable is written by every iteration (§11.3): a reference
// parameter that may be it reads a value that is final only after the loop.
fn pfor<F>(n: i64, t: const i64&, seen: distinct i64[:]) {
    par for i in n { F(i); seen[i] = t; }
}

fn main() {
    var total = 0;
    var seen: i64[>..] = [0, 0, 0, 0];
    pfor(4, total, seen) { total += it + 1; }
    print(total, " ", seen);
}
