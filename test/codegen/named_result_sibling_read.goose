// warning: `a` is copied on return rather than built where the result goes: another return's value may read or write it
// warning: `b` is copied on return rather than built where the result goes: another return's value may read or write it
// A replacement for a named result must not overwrite its local while
// a later result still needs that local (§7.3).
fn first(early: bool) -> i64[>..], i64 {
    var a: i64[>..] = [1, 2];
    if early { return a, 0; }
    return [10, 20], a[0];
}

fn middle(early: bool) -> i64, i64[>..], i64, i64 {
    var b: i64[>..] = [3, 4];
    if early { return 5, b, 6, 7; }
    return 8, [30, 40], 9, b[1];
}

// A read before the replacement is safe, as is a read after the local
// itself is returned in place. Neither should disable the optimization.
fn earlier(early: bool) -> i64, i64[>..] {
    var c: i64[>..] = [5, 6];
    if early { return 0, c; }
    return c[0], [50, 60];
}

fn already_in_place() -> i64[>..], i64 {
    var d: i64[>..] = [7, 8];
    return d, d[0];
}

fn main() {
    let a1, n1 = first(true);
    let a2, n2 = first(false);
    print(a1, " ", n1);
    print(a2, " ", n2);
    let x1, b1, y1, z1 = middle(true);
    let x2, b2, y2, z2 = middle(false);
    print(x1, " ", b1, " ", y1, " ", z1);
    print(x2, " ", b2, " ", y2, " ", z2);
    let n3, c = earlier(false);
    let d, n4 = already_in_place();
    print(n3, " ", c);
    print(d, " ", n4);
}
