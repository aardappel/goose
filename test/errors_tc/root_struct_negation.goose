// error: cannot negate a value of type Counter
root struct Counter { n: i64 }
fn main() {
    var counter = Counter { 4 };
    print(-counter);
}
