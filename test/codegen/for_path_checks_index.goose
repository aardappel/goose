// The index of for_path_checks, below another index (§6.5).
struct Holder { grids: ((i64[2])[2])[>..]& }
fn walk(h: Holder&, then: ((i64[2])[2])[>..]&, i: i64, j: i64) {
    for x in h.grids[i][j] {
        print(x);
        h.grids .= then;
    }
}
fn main() {
    var two: ((i64[2])[2])[>..] = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]];
    var one: ((i64[2])[2])[>..] = [[[10, 20], [30, 40]]];
    var h = Holder { two };
    walk(h, one, 0, 1);
    h.grids .= two;
    walk(h, one, 1, 0);
}
