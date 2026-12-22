// error: r is storage the iterations of this par for write
// A length is read like any value where an iteration can change it: g[2],
// an array with a length of its own, is pushed to by iteration 2 while
// every iteration reads its length through r (§11.3).
fn main() {
    var g: (i64[..8])[4] = [[]; 4];
    var out: i64[>..] = [0, 0, 0, 0];
    let r = &g[2];
    par for i in 4 {
        g[i].push(i);
        out[i] = r.len;
    }
    print(out);
}
