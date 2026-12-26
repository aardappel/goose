// error: n is accumulated with += elsewhere in this par for body
// A reduction of an inner marked loop on a variable from outside both loops
// is the outer loop's too, under the one operator (§11.3).
fn mix(xs: const i64[:]) -> i64 {
    var n = 1;
    par for p in 4 {
        let run = xs.chunk(p, 4);
        simd for x in run { n += x; }
        n *= 2;
    }
    return n;
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4, 5, 6, 7, 8];
    print(mix(a));
}
