enum Shape { Circle { r: f64 }, Point }
enum Opt<T> { A, B { v: T } }
struct Pair { x: i64, y: i64 }

fn main() {
    // Variant projection through a const-for type parameter.
    const for <E> in types<Shape> {
        let c = E.Circle { r: 2.5 };
        print(c.r);
    }

    // Statements before a local fn see the const-for binding, while nested
    // function bodies see sibling local fns declared later in the block (§7.5).
    const for <g> in [10] {
        let before = g;
        fn f() -> i64 { g() }
        fn g() -> i64 { 42 }
        print(before, " ", f());
    }

    // Generic enum variant constants keep their variant name under fields<T>.
    let p = Pair { x: 7, y: 8 };
    const for <N, A> in fields<Pair> {
        let o: Opt<i64> = Opt<i64>.A;
        match o {
            A => print(N, "=", p.A),
            B b => print(b.v),
        }
    }

    // Multi-initializer let bindings hide expansion names left-to-right.
    const for <C> in [99] {
        let first = C;
        let C, second = 1, C;
        print(first, " ", C, " ", second);
    }
}
