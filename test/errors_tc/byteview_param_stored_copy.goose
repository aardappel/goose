// error: cannot call clear: it shrinks b while s is still used
// A holder copied out of a parameter's storage holds the `bytes_of` view the
// body stored there before (§§5.1, 12).
struct View { bytes: const u8[:] }
struct A { view: View, n: i64 }

fn clear(s: const u8[:], b: i64[>..]&) {
    b.clear();
    b.push(9);
    print(s[0]);
}
fn f(a: A&, b: i64[>..]&) {
    a.view.bytes = bytes_of(b);
    let c = a.view;
    clear(c.bytes, b);
}

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var a = A { View { "abc" }, 1 };
    f(a, b);
}
