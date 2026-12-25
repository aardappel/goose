// error: this simd for needs an enclosing function
let total = {
    reduce var sum = 0.0;
    simd for i in 4 { sum += i; }
    sum
};
fn main() { print(total); }
