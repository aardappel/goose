// error: linear qualifies a reference, a slice, a struct or an integer handle, not u8[>..]
// An array holds its elements already, as the variable declaring it.
fn f(xs: linear u8[>..]) {}
fn main() {}
