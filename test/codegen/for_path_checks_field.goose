// The index of for_path_checks, below a field of its element (§6.5).
struct Row { items: i64[3] }
struct Holder { rows: Row[>..]& }
fn walk(h: Holder&, then: Row[>..]&, i: i64) {
    for x in h.rows[i].items {
        print(x);
        h.rows .= then;
    }
}
fn main() {
    var two: Row[>..] = [Row { [1, 2, 3] }, Row { [4, 5, 6] }];
    var one: Row[>..] = [Row { [10, 20, 30] }];
    var h = Holder { two };
    walk(h, one, 0);
    h.rows .= two;
    walk(h, one, 1);
}
