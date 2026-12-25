// error: operator *= cannot be applied to Counter
root struct Counter { n: i64 }
fn main() {
    var counter = Counter { 4 };
    counter *= 2;
}
