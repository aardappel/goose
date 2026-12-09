// error: nested in a variable-size prefix or an ADT payload and has no header of its own
struct Inner { tail: i64[>..] }
struct Outer { prefix: i64[..], inner: Inner }

fn format(out: u8[>..]&, v: const Inner&) {
    out.format(v.tail.len);
}

fn main() {
    let o = Outer { prefix: [1, 2], inner: Inner { tail: [3, 4, 5] } };
    print(o);
}
