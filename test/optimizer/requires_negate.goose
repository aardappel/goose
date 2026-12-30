// Negation precedes widening to i64. In release -i8.min wraps to i8.min.
fn negated(n: i8, y: i64) requires -n == y { print(-n, " ", y); }
fn main() {
    negated(-128, -128);
    negated(-128, 128);
}
