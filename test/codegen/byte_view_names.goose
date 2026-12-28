// This program takes no byte views. Its string can never alias an i64 array.
struct View { bytes: const u8[:] }
var shared = View { "abcdefgh" };
var b: i64[>..] = [1, 2, 3, 4];

fn nobytes_of(s: const u8[:], o: i64[:]) {
    par for i in o.len { o[i] = s[o.len - 1 - i]; }
}

fn main() {
    let v = shared;
    nobytes_of(v.bytes, b[..]);
    print(b);
}
