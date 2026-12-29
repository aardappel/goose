// xfail: stdout-O0,O2 [10, 6, 7]
// A `for` loads the references on the path to its sequence again on every
// iteration (§6.5), so once the body points r at `then`, r[i] is checked
// against the length of `then` (§3.3).
fn walk(first: (i64[..4])[>..]&, then: (i64[..4])[>..]&, i: i64) {
    var seen: i64[>..] = [];
    var r .= first;
    for x in r[i] {
        seen.push(x);
        r .= then;
    }
    print(seen);
}
fn main() {
    var two: (i64[..4])[>..] = [[1, 2, 3], [10, 20, 30]];
    var one: (i64[..4])[>..] = [[1, 2, 3], [5, 6, 7]];
    one.pop();
    walk(two, one, two.len - 1);
}
