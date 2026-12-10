// error: cannot call replace_next: it may shrink b.values while xs is still used
// replace_next clears the values of the S that s links to while xs is still
// used. main passes a, which links to b, and a view of b.values (§5.1).
root struct S { next: S&?, values: i64[>..] }

fn replace(s: S&, xs: const i64[:]) -> i64 {
    s.values.clear();
    return xs[0];
}

fn replace_next(s: S&, xs: const i64[:]) -> i64 {
    let next = s.next;
    if next { return replace(next, xs); }
    return 0;
}

fn main() {
    var b = S { null, [2, 3] };
    var a = S { b, [1] };
    print(replace_next(a, b.values[..]));
}
