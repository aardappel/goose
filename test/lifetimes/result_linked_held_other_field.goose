// next_a's result is a held operand while clear_b clears another field of the
// same root type (§5.1).
root struct S { next: S&?, a: u8[>..], b: u8[>..] }

fn next_a(x: S&) -> const u8[:] {
    let n = x.next;
    if n { return n.a[..]; }
    return x.a[..];
}

fn clear_b(x: S&) -> i64 {
    x.b.clear();
    return 0;
}

fn take(s: const u8[:], k: i64) -> i64 {
    return s.len + k;
}

fn main() {
    var s2 = S { null, [1], [2] };
    var s1 = S { s2, [3], [4] };
    print(take(next_a(s1), clear_b(s2)));
}
