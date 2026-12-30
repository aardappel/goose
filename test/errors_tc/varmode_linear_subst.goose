// error: linear qualifies a reference, a slice, a struct or an integer handle, not E..
// Substituting `T = linear E` into `T..` keeps `linear` so ValidateLinear rejects it.
enum E { A, B { x: i64 } }
struct Holder<T> { x: T.. }

fn main() {
    let h = Holder<linear E> { x: E.A };
    print(h.x == E.A);
}
