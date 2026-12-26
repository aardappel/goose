// error: a is both indexed and chunked at the iteration's index
// The element bound by walking &a and the chunks of a overlap (§11.3).
fn main() {
    var a: i64[4] = [1, 2, 3, 4];
    par for &x, i in &a {
        if i < 2 {
            let c = a.chunk(i, 2);
            for &y in c { y = x; }
        }
    }
    print(a);
}
