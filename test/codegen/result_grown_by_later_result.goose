// warning: `a` is copied on return rather than built where the result goes: a later value of the return may write it
// Whatever length the first result has after the block grew a, the receiver
// holds one array: what it pushes is its last element (§§4.1, 7.3).
fn f() -> i64[>..], i64 {
    var a: i64[>..] = [1, 2];
    return a, block { a.push(3); a.push(4); 5 };
}
fn main() {
    var a, b = f();
    a.push(9);
    print(a[a.len - 1]);
}
