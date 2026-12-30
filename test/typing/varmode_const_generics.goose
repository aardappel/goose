// `const` on an ADT argument stays on `T..` across generic substitution and
// call-site type binding, whether `T` is given fixed-mode `const Shape` or
// inferred from `const Shape..`.
enum Shape { Empty, Box { v: i64 } }

struct Holder<T> { x: T.. }
struct Wrap<U> { x: U }

fn read_wrap<T>(w: const Wrap<T..>&) -> i64 {
    match w.x {
        Empty => 0,
        Box &b => b.v,
    }
}

fn read_holder<T>(h: const Holder<T>&) -> i64 {
    match h.x {
        Empty => 0,
        Box &b => b.v,
    }
}

fn main() {
    let w = Wrap<const Shape..> { x: Shape.Box { v: 19 } };
    let h = Holder<const Shape> { x: Shape.Box { v: 23 } };
    print(read_wrap(w), " ", read_holder(h));
}
