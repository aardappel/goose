// xfail: typecheck cannot call replace_next: it may shrink source while xs is still used
// replace_next shrinks the values of the S that a links to. a's record leads only to b, so the call cannot shrink source while xs views it (§5.1).
root struct S { next: S&?, values: i64[>..] }

fn replace(s: S&, xs: const i64[:]) {
    s.values.clear();
    s.values.append(xs);
}

fn replace_next(s: S&, xs: const i64[:]) {
    let next = s.next;
    if next { replace(next, xs); }
}

fn main() {
    var b = S { null, [2] };
    var a = S { b, [1] };
    var source: i64[>..] = [42];
    replace_next(a, source[..]);
    print(a.values[0], " ", b.values[0]);
}
