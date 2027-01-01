// A `for` loads the references on the path to its sequence again on every
// iteration, and evaluates an index on it once (§6.5): the element that index
// names is checked against the array the reference leads to by then. The
// fixtures for_path_checks_* do the same below a field, an index and `&`.
struct Holder { rows: (i64[3])[>..]& }
fn walk(h: Holder&, then: (i64[3])[>..]&, i: i64) {
    for &x in h.rows[i] {
        print(x);
        h.rows .= then;
    }
}
fn main() {
    var three: (i64[3])[>..] = [[1, 2, 3], [4, 5, 6], [7, 8, 9]];
    var two: (i64[3])[>..] = [[10, 20, 30], [40, 50, 60]];
    var h = Holder { three };
    walk(h, two, 1);
    h.rows .= three;
    walk(h, two, 2);
}
