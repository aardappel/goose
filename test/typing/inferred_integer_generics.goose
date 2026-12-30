// dump-runtime
let N = 99;

fn capacity<i64 N>(a: u8[..N]&) -> i64 {
    const assert N >= 0, "nonnegative capacity";
    var zeros: i64[N] = [0; N];
    N * 100 + zeros.len * 10 + a.cap
}

fn duplicate<T, i64 N>(a: T[N]) -> T[N] { a }

fn shared<i64 N>(a: u8[..N]&, b: u8[..N]&) -> i64 { N + a.len + b.len }

fn rank(a: u8[..3]&) -> i64 { 1 }
fn rank<i64 N>(a: u8[..N]&) -> i64 { N }
fn rank(a: u8[:]) -> i64 { -1 }

fn append_one<i64 N>(a: u8[..N]&) { push(a, 1); }

fn nested(a: u8[..3]&) -> i64 {
    let N = 99;
    fn local<i64 N>(b: u8[..N]&) -> i64 { N + b.len }
    local(a) + N
}

fn const_for_shadow<i64 N>(a: u8[..N]&) {
    const for <N> in [1, 2] {
        var z: i64[..N] = [];
        print(N, " ", z.cap);
    }
}

fn match_generic<i64 N>(x: i64, a: u8[..N]&) -> i64 {
    match x { N => 1, _ => 2 }
}

fn main() {
    var a: u8[..3] = [];
    var b: u8[..7] = [];
    print(capacity(a), " ", capacity(b), " ", capacity(a));
    print(shared(a, a));
    print(rank(a), " ", rank(b));
    append_one(a);
    print(a.len, " ", nested(a));
    let x = duplicate([1, 2, 3]);
    let y = duplicate([4, 5]);
    print(x.len, " ", y.len, " ", x[2], " ", y[1]);
    const_for_shadow(a);
    print(match_generic(3, a));
    print(N);
}
