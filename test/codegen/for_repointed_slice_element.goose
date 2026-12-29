// xfail: stdout-O0,O1,O2 [1, 2]
// The loop loads t, a slice on the path to its sequence, again on every
// iteration (§6.5), so its second element is that of d[0].
fn main() {
    let c = [[1, 2], [3, 4]];
    let d = [[5, 6], [7, 8]];
    var t = c[..];
    var seen: i64[>..] = [];
    for x in t[0] {
        seen.push(x);
        t = d[..];
    }
    print(seen);
}
