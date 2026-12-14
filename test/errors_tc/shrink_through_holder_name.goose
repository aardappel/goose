// error: cannot clear Buffer.text reached through v while s is still used
// A holder can name one buffer twice. The text field belongs to Buffer, not View (#464).
root struct Buffer { text: u8[>..] }
struct View { src: Buffer&, dst: Buffer& }

fn transfer(v: View&) -> i64 {
    let s = v.src.text[..];
    v.dst.text.clear();
    return s.len;
}

fn main() {
    var buffer = Buffer { text: [1] };
    var v = View { src: buffer, dst: buffer };
    print(transfer(v));
}
