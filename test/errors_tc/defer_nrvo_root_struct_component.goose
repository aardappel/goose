// error: returns by name and so builds at its destination
root struct Holder { refs: (u8[>..]&)[>..] }

fn bad() -> u8[>..] {
    var out: u8[>..] = [1, 2];
    var h = Holder { refs: [] };
    h.refs.push(out);
    defer { h.refs[0].push(3); }
    return out;
}

fn main() {
    print(bad());
}
