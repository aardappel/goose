// error: cannot assign through this path (const, or a read-only instantiation, §9.5)
// The element at the iteration's index is the iteration's to write only as
// far as the array is writable where the loop stands (§11.3): a bytes_of
// view handed to a `u8[:]` parameter stays read-only inside a marked loop, as
// it is in a plain one.
fn zero(xs: u8[:]) {
    par for i in xs.len { xs[i] = 0; }
}
fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    zero(bytes_of(a));
    print(a);
}
