// The index of for_path_checks, below a `&` (§6.5).
struct Holder { rows: (i64[3])[>..]& }
fn walk(h: Holder&, then: (i64[3])[>..]&, i: i64) {
    for x in &h.rows[i] {
        print(x);
        h.rows .= then;
    }
}
fn main() {
    var two: (i64[3])[>..] = [[1, 2, 3], [4, 5, 6]];
    var one: (i64[3])[>..] = [[10, 20, 30]];
    var h = Holder { two };
    walk(h, one, 0);
    h.rows .= two;
    walk(h, one, 1);
}
