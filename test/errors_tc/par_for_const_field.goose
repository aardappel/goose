// error: cannot assign through this path (const, or a read-only instantiation, §9.5)
// The element at the iteration's index is as writable as the path to it
// (§11.3): one inside a const field is read-only, as in a plain loop.
struct Inner { vals: i64[4] }
struct Outer { inner: const Inner, n: i64 }

fn main() {
    var o = Outer { inner: Inner { vals: [1, 2, 3, 4] }, n: 0 };
    par for i in 4 { o.inner.vals[i] = 7; }
    print(o.inner.vals);
}
