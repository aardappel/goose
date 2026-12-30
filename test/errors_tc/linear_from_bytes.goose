// error: is a linear value, which an image cannot create
struct Handle { id: i64 }
trusted fn close(h: linear Handle) {}
fn main() {
    var bytes: u8[>..] = [];
    var handles, ok = from_bytes<(linear Handle)[>..]>(bytes[..]);
    if ok && handles.len > 0 { close(handles.pop()); }
}
