// dump-runtime: read types are available without building an instance (#201).
struct Node { key: u32, next: Node&<u32> }
struct Header<T> { tag: u8, pad 3, item: T, count: varint, data: u8[>..] }
struct Box<T> { value: T }
struct Empty {}
enum Payload<T> { Item { item: T }, None }

fn inspect<T>() {
    const for <N, A, U> in fields<Header<T>> {
        const if N == "tag" { const assert same<U, u8>, "tag"; }
        else const if N == "item" { const assert same<U, T>, "item"; }
        else const if N == "count" { const assert same<U, i64>, "decoded varint"; }
        else { const assert same<U, u8[>..]>, "resizable field"; }
        print(N);
    }
    const for <VName, V> in variants<Payload<T>> {
        const for <N, A, U> in fields<V> {
            const assert same<U, T>, "substituted payload";
            print(VName, ".", N);
        }
    }
}

// The empty expansion leaves a value-producing match. The other one
// contributes a statement arm through the generic field's type.
fn nested<T>(n: i64) {
    match n {
        const for <N, A, U> in fields<Box<T>> {
            const for <N, B, U> in fields<U> { 0 => if true { print(N); }, }
        },
        _ => 42,
    }
}

fn main() {
    inspect<i32>();
    const for <N, A, U> in fields<Node> {
        const if N == "next" { const assert same<U, Node&>, "loaded link"; }
        else { const assert same<U, u32>, "key"; }
    }
    let box = Box<bool> { const for <N, A, U> in fields<Box<bool>> { A: default<U>(), } };
    const for <N, A, U> in fields<Box<bool>> {
        let value: U = box.A;
        print(value);
    }
    nested<Box<i64>>(0);
    print(nested<Empty>(0));
}
