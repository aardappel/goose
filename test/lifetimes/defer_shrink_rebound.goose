// A defer's shrink is judged again at each exit that runs it, against the
// views as the code after the defer left them (§5.1, §6.6). What that code
// declares is gone by then, and what the body stores after its own shrink
// comes after it.
struct Hold { s: u8[:] }

fn main() {
    var a: u8[>..] = [1, 2, 3];
    var c: u8[>..] = [4, 5];
    var b: u8[>..] = [];
    b.append("hello");
    var h = Hold { s: a[..] };
    {
        defer b.clear();
        h.s = c[..];
        let t = b[..];
        defer print(t);
    }
    print(h.s.len, " ", b.len);
    var refs: (u8&)[>..] = [];
    let n = block {
        defer { b.clear(); b.append("A"); refs.push(b[0]); }
        b.append("xyz");
        let t = b[..];
        if t.len > 2 { break 1; }
        print(t);
        2
    };
    print(n, " ", refs[0]);
}
