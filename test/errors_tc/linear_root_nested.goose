// error: field task of root struct Owner holds a linear value
struct Task { buf: linear u8[:] }
root struct Owner { task: Task }
fn main() {}
