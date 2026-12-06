// error: a global of type linear Buf& would hold its obligation for good
// A global has no scope exit, and a non-optional handle no empty value
// take() could leave behind.
struct Buf { n: i64 }
var bufs: Buf[>..] = [Buf { n: 1 }];
var held: linear Buf& = bufs[0];
fn main() {}
