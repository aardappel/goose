// error: cannot clear b while w is still used
// A holder returned out of a root struct's field holds the `bytes_of` view a
// callee stored in that field (§§5.1, 12).
struct View { bytes: const u8[:] }
root struct A { view: View }

fn fill(a: A&, x: const u8[:]) { a.view = View { x }; }
fn view(a: const A&) -> View { return a.view; }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { View { "abc" } };
    fill(a, bytes_of(b));
    let v = view(a);
    let w = v.bytes;
    b.clear();
    b.push(9);
    print(w[0]);
}
