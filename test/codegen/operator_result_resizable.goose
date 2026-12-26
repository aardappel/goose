// As operator_result_limited_assign, for a resizable array, and where the
// result is an argument, an element or a field (§4.2).
struct Holder { n: i64, v: i64[..3] }
fn count(a: i64[>..]) -> i64 { a.len }
fn main() {
    let b = [1, 2];
    let a: i64[>..] = b + b;
    let h = Holder { n: 1, v: -b };
    let w: i64[..3][2] = [b + b, b * b];
    print(a, " ", count(b + b), " ", h, " ", w);
}
