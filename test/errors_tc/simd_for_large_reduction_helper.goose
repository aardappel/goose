// error: the body of this simd for needs a data stack
fn term(i: i64) -> i64 {
    var tmp: i64[513] = [1; 513];
    return tmp[i];
}

fn main() {
    reduce var sum = 0.0;
    simd for i in 4 { sum += term(i); }
    print(sum);
}
