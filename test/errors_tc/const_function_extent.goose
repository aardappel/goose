// error: array size K names a local variable, not a constant
let K = 3;
fn main() {
    let K = 4;
    const assert same<fn(i64[K]), fn(i64[3])>, "signature";
}
