// A local named like a struct type must not shadow the type's C name.
struct d { x: i64 }

inline fn sum(n: i64) -> i64 {
    let d = d { n };
    let e = d { n + 1 };
    return d.x + e.x;
}

fn main() {
    let d = d { 10 };
    let e = d { 20 };
    print(d.x + e.x);
    print(sum(4));
}
