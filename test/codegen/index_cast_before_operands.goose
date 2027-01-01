// A conversion to an index type checks its value in every build (§3.11), and
// as an argument does so before the next argument runs (§2): v[i] needs no
// check after it where v is at least as long as nodes.
var nodes: i64[>..] = [10, 20, 30];
type Id = u32 in nodes;
fn two(l: Id, r: i64) -> i64 { return nodes[l] + r; }
fn pick(v: i64[:], i: i64) -> i64 {
    if v.len < nodes.len { return 0; }
    return two(i as Id, v[v[i]]);
}
fn main() {
    let v = [0, 2, 1, 0];
    print(pick(v, 1));
    print(pick(v, 1000000000000));
}
