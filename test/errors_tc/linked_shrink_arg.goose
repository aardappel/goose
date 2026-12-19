// error: cannot call replace_next: it may shrink b.values while xs is still used
// The pair replace_next passes on to main may name one array (§5.1).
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
    replace_next(a, b.values[..]);
}
