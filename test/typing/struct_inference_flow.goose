struct Pair<T> { a: T, b: T }

fn main() {
    let n: i64;
    let pair = Pair { block { n = 9; n }, n + 1 };
    print(pair.a, " ", pair.b, " ", n);
}
