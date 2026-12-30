// error: cannot end a block with a value that may point into xs: the defer at
// A block's value is complete before the defers written in the block run.
fn main() {
    var xs: i64[>..] = [1, 2];
    let r: const i64[:] = {
        defer { xs.pop(); xs.push(555); }
        xs[..]
    };
    print(r[1]);
}
