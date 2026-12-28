// Neither a user overload nor a local view puts a byte view in shared.
struct View { bytes: const u8[:] }
var shared = View { "abcdefgh" };
var b: i64[>..] = [1, 2, 3, 4];

fn nobytes_of(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}
fn bytes_of(x: i64) -> i64 { x }

fn main() {
    let v = shared;
    nobytes_of(v.bytes, b[..]);
    assert(bytes_of(b[0]) == 100);
    assert(bytes_of(b).len == 32);
    print(b);
}
