// error: cannot break with a value that may point into xs: the defer at
// A break's value is complete before the defers of the blocks it leaves run.
fn main() {
    var xs: i64[>..<] = [1, 2];
    let r: i64& .= block {
        defer { xs.pop(); xs.push(4); }
        break xs[1];
    };
    print(r);
}
