// error: constant integer expression expected for array fill count
let N: i64[3] = [0; 3];
fn invalid<i64 N>(a: i64[N]) -> i64 {
    let b = [0; N.len];
    b.len
}
fn main() { print(invalid([1, 2])); }
