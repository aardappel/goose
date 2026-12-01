// The view of a plain field's value outlives the handle it was read
// through: r names what b.data was bound to, the global run, which the
// release of b does not free -- only b's slot goes (§5.5). It is the field
// an own value holds whose run the consume takes, not a stored slice's.
import slot_pool;
struct Buf { data: u8[:] }
var bufs = slot_pool<Buf> {};
let bytes: u8[] = [0; 1024];
fn main() {
    let b = bufs.take(Buf { bytes[..32] });
    let r: u8[:] = b.data;
    bufs.release(b);
    print(r.len);
}
