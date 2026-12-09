// error: slot_pool.recycle_all: elements that hold linear values are given up with release_all, whose block consumes what each holds
// Every slot made available again at once, with what the elements hold
// still in them.
import slice_pool;
import slot_pool;
struct Conn { id: i64, input: linear u8[:] }
var bytes = slice_pool<u8> {};
var conns = slot_pool<Conn> {};
fn main() { conns.recycle_all(); }
