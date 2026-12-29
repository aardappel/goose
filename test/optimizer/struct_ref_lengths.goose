// A reference bound to a struct is another name for it: what is known of the
// lengths of its fields under one name holds under the other, whether the
// reference is a local or the parameter of an inlined call.

struct Inner { k: i64, items: i64[>..] }
struct Outer { n: i64, inner: Inner }

fn get(o: Outer&, i: i64) -> i64 { o.inner.items[i] } // bce:elide
fn put(o: Outer&, v: i64) { o.inner.items.push(v); }
fn cut(o: Outer&) { o.inner.items.pop(); }
fn deep(o: Outer&) -> i64 {
    let a = o;
    let b = a;
    let c = b.inner;
    var t = 0;
    for i in o.inner.items.len { t += c.items[i] + get(b, i); } // bce:elide
    t
}

fn main() {
    var o = Outer { n: 0, inner: Inner { k: 1, items: [] } };
    let r = o;
    for i in 8 { put(r, i); }
    print(deep(o));
    let n = o.inner.items.len;
    var at = 0;
    for x in r.inner.items { if x == 6 { at = x; } }
    if at >= 0 && at < r.inner.items.len {
        print(o.inner.items[at]); // bce:elide
        put(o, 9);
        print(r.inner.items[at]); // bce:elide
        cut(r);
        cut(o);
        print(o.inner.items[at]); // bce:keep
    }
}
