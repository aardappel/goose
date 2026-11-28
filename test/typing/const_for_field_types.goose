struct Mixed { n: i64, count: varint, label: const u8[:], items: i64[:] }
struct Box<T> { value: T }
struct Pair<T> { first: T, second: T }
struct Empty {}
enum Shape { Circle { r: i64, tag: u8[..4] }, Dot }

fn classify<U>() {
    const if same<U, i64> { print("i64"); }
    else const if same<U, const u8[:]> { print("const u8[:]"); }
    else const if same<U, i64[:]> { print("i64[:]"); }
    else const if same<U, u8[..4]> { print("u8[..4]"); }
    else { print("other"); }
}

// U is the read type, so a varint field is i64 here.
fn fields_of<T>(v: T&) {
    const for <N, A, U> in fields<T> {
        print(N, ": ");
        let copied: U = v.A;
        const if same<U, i64> { let read: i64 = v.A; }
        classify<U>();
    }
}

fn fields_of_box<T>(v: Box<T>&) {
    const for <N, A, U> in fields<Box<T>> {
        print(N, ": ");
        let copied: U = v.A;
        // An outer U may be the source of an inner expansion.
        const for <V> in types<U> {
            const if same<V, U> { print("same type"); }
        }
    }
}

fn show<T>(v: T) {
    match v {
        const for <N, V> in variants<T> {
            V c => {
                const for <F, A, U> in fields<V> {
                    print(N, ".", F, ": ");
                    let copied: U = c.A;
                    const if same<U, i64> { let read: i64 = c.A; }
                    classify<U>();
                }
            },
        }
    }
}

fn copy_value<T>(v: T&) -> T {
    T { const for <N, A, U> in fields<T> { A: v.A, } }
}

fn main() {
    var backing: i64[2] = [1, 2];
    var mixed = Mixed { 1, 300, "hi", backing[..] };
    fields_of(mixed);
    let box = Box<i32> { 5 };
    fields_of_box(box);
    let circle: Shape = Shape.Circle { 2, "tag" };
    let dot: Shape = Shape.Dot;
    show(circle);
    show(dot);
    let original = Pair<i64> { 4, 5 };
    let pair = copy_value(original);
    print(pair.first + pair.second);
    const for <N, A, U> in fields<Empty> { nonexistent(N, A, U); }
}
