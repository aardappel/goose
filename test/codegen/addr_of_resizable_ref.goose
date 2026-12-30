// `&r` where r is a reference to a resizable, used as a value: a reference
// parameter of every resizable kind printed, formatted and rendered with
// str, and a field reached through reflection, which binds a block's
// parameter as a reference. Each once recursed in codegen without end.
root struct S {
    first: i64[>..],
    code: varint,
    text: u8[],
    second: i64[>..<]
}

fn visit<T, F>(s: T&) {
    const for <N, A> in fields<T> { F(N, &s.A); }
}

fn grow_only(v: i64[>..]&) { print(&v); }
fn grow_shrink(v: i64[>..<]&) {
    var o: u8[>..] = [];
    format(o, &v);
    print(o);
}
fn text(v: u8[>..]&) {
    let s = str(&v);
    print(s, " ", s.len);
}

fn main() {
    var a: i64[>..] = [1, 2];
    grow_only(a);
    var b: i64[>..<] = [3];
    grow_shrink(b);
    var c: u8[>..] = "hi";
    text(c);
    var s = S { [4], 1234, "hello", [5] };
    visit(s) { name, field => print(name, "=", &field); }
}
