// error: this par for needs an enclosing function
let total = {
    var sum = 0;
    par for i in 4 { sum += i; }
    sum
};
fn main() { print(total); }
