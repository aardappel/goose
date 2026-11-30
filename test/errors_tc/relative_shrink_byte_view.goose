// xfail: accepts-invalid
// error: removed element
// buffer.cursor links to a byte of data's bytes_of view, which the clear removes (§5.1).
struct Buffer { cursor: const u8&<u32>?, data: i64[>..] }

fn main() {
    var buffer = Buffer { data: [7, 8] };
    buffer.cursor .= buffer.data.bytes_of()[1];
    buffer.data.clear();
}
