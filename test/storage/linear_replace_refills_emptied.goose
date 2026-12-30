// A struct variable emptied whole by `take` holds a value again once
// `replace` stores into one of its fields, whether the take ran before the
// replace or inside its new value: the field now holds that value, and the
// variable owes it.
struct Buf { n: i64 }
struct Conn { fd: i64, scratch: linear Buf?, spare: linear Buf? }

var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& {
    print("alloc:", n);
    return bufs.push(Buf { n: n });
}
trusted fn buf_release(b: linear Buf&) { print("free:", b.n); }
fn buf_drop(b: linear Buf?) { if b { buf_release(b); } }
fn conn_drop(c: Conn) { buf_drop(take(c.scratch)); buf_drop(take(c.spare)); }
fn recycle(c: Conn) -> linear Buf? { conn_drop(c); return buf_take(3); }

// Emptied inside the new value.
fn inside() {
    var c = Conn { fd: 1, scratch: buf_take(1), spare: buf_take(2) };
    let old = replace(c.scratch, recycle(take(c)));
    buf_drop(old);
    conn_drop(c);
}

// Emptied before the replace.
fn before() {
    var c = Conn { fd: 4, scratch: buf_take(4), spare: null };
    conn_drop(take(c));
    let old = replace(c.scratch, buf_take(5));
    buf_drop(old);
    conn_drop(c);
}

fn main() {
    inside();
    before();
}
