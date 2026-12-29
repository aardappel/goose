// error: cannot call replace_next
// The linked owner may be b, where xs views the very field that shrinks.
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
