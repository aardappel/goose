// error: cannot clear b while v is still used
// A callee loads a `bytes_of` view through the references its argument holds.
// It was stored after those references were made (§§5.1, 12).
struct View { bytes: const u8[:] }
struct Inner { view: const View& }
struct Outer { inner: const Inner& }

fn bytes(o: const Outer&) -> const u8[:] { return o.inner.view.bytes; }

fn main() {
    var b: i64[>..] = [1, 2, 3, 4];
    var view = View { "abc" };
    let inner = Inner { view };
    let outer = Outer { inner };
    view.bytes = bytes_of(b);
    let v = bytes(outer);
    b.clear();
    b.push(9);
    print(v[0]);
}
