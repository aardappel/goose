// A back edge that breaks what the entry call gave a recursive fn's body is
// checked as a call of its own (§7.8): rotating arrays two of which the entry
// call made one, a prefix that is a literal at the entry and a view of the
// output's copy after it, and a link that is null at the entry and a node of
// a global pool after it, which the body stores as a relative link.
struct Node { v: i64, next: Node&<u32>? }
var pool: Node[>..] = [];

recursive fn rotate(a: i64[>..]&, b: i64[>..]&, c: i64[>..]&, d: i64[>..]&, n: i64) {
    a.push(n);
    if n > 0 { rotate(b, c, d, a, n - 1); }
}

recursive fn label(prefix: const u8[:], names: u8[>..]&, out: u8[>..]&, n: i64) {
    out.append(prefix);
    out.push(' ');
    if n > 0 { label(names[0..n], names, out, n - 1); }
}

recursive fn chain(next: Node&?, n: i64) -> Node& {
    let me .= pool.push(Node { v: n, next: next });
    if n == 0 { return me; }
    return chain(me, n - 1);
}

fn main() {
    var x: i64[>..] = [];
    var y: i64[>..] = [];
    var z: i64[>..] = [];
    rotate(x, x, y, z, 9);
    print(x, " ", y, " ", z);

    var names: u8[>..] = [];
    names.append("abc");
    var out: u8[>..] = [];
    label("lit", names, out, 3);
    print(out);

    var at: Node&? = chain(null, 3);
    var sum = 0;
    loop {
        guard at else { break; }
        sum = sum * 10 + at.v;
        at .= at.next;
    }
    print(sum);
}
