// The return abandons the global's new contents, so G is empty and a push lands at its start (§§4.4, 7.3).
var G: i64[>..] = [10, 20, 30];

fn fill(stop: bool) { G = [1, if stop { return; } else { 2 }]; }

fn main() {
    fill(true);
    print(G.len, " ", G);
    G.push(5);
    print(G.len, " ", G);
}
