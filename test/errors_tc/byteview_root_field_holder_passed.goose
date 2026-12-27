// error: cannot clear b while v is still used
// A holder passed by value out of a root struct's field holds the `bytes_of`
// view that field does (§§5.1, 12).
struct View { bytes: const u8[:] }
root struct A { view: View }

fn get(v: View) -> const u8[:] { return v.bytes; }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    let a = A { View { bytes_of(b) } };
    let v = get(a.view);
    b.clear();
    b.push(9);
    print(v[0]);
}
