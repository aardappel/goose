// error: cannot clear b while w is still used
// A holder read out of a root struct's field holds the `bytes_of` view that
// field does (§§5.1, 12).
struct View { bytes: const u8[:] }
root struct A { view: View }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { View { bytes_of(b) } };
    let v = a.view;
    let w = v.bytes;
    b.clear();
    b.push(9);
    print(w[0]);
}
