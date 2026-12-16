// Two fields of one root type, each reached through one struct of
// references, are different arrays, whichever S each belongs to (§5.1, §9.2,
// #464). Each function is a case of its own, which main runs in order.
root struct S { a: u8[>..], b: u8[>..] }
struct View { x: S&, y: S& }

// two_owners: clear_len clears one S's b while s views another S's a (§5.1,
// §9.2, #464).
fn two_owners_clear_len(dst: S&, s: const u8[:]) -> i64 {
    dst.b.clear();
    return s.len;
}

fn two_owners_transfer(v: View&) -> i64 {
    return two_owners_clear_len(v.x, v.y.a[..]);
}

fn two_owners() {
    var s1 = S { a: [1], b: [2] };
    var s2 = S { a: [3], b: [4] };
    var v = View { x: s1, y: s2 };
    print(two_owners_transfer(v), " ", s1.b.len);
}

// one_owner: As two_owners, with both references to one S (§5.1, #464).
fn one_owner_clear_len(dst: S&, s: const u8[:]) -> i64 {
    dst.b.clear();
    return s.len;
}

fn one_owner_transfer(v: View&) -> i64 {
    return one_owner_clear_len(v.x, v.y.a[..]);
}

fn one_owner() {
    var s = S { a: [1], b: [2] };
    var v = View { x: s, y: s };
    print(one_owner_transfer(v), " ", s.b.len);
}

fn main() {
    two_owners();
    one_owner();
}
