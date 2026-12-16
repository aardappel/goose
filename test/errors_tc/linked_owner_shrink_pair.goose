// error: cannot call f: it shrinks b.values while
// f views the values of the S that s links to while clear_get clears t's. main
// passes a, which links to b, and b as t: the view is of some S's values, not
// of a's, so the call may make the two one array (§5.1).
root struct S { next: S&?, values: i64[>..] }

fn clear_get(t: S&, xs: const i64[:]) -> i64 {
    t.values.clear();
    return xs[0];
}

fn f(s: S&, t: S&) -> i64 {
    let n = s.next;
    if n { return clear_get(t, n.values[..]); }
    return 0;
}

fn main() {
    var b = S { null, [2, 3] };
    var a = S { b, [1] };
    print(f(a, b));
}
