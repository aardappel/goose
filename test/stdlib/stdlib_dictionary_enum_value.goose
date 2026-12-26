// A dictionary's unused slots hold default<V>(), an enum's first variant
// (§4.2): with `None` first, a payload without a default of its own is fine.
import dictionary;
import std;

enum Option<T> { None, Some { v: T } }

fn show(d: dictionary<i64, Option<u64&>>&, k: i64) {
    let o = get(d, k);
    if o {
        match o {
            Some s => print(k, " some ", s.v),
            None => print(k, " none"),
        }
    } else {
        print(k, " absent");
    }
}

fn main() {
    var n: u64 = 7;
    var d = dictionary<i64, Option<u64&>> {};
    // Past the first growth, which fills the new slots with the default.
    for i in 20 {
        if i % 2 == 0 { d.insert(i, Option<u64&>.None); }
        else { d.insert(i, Option<u64&>.Some { v: n }); }
    }
    n = 8;
    print(d.count);
    show(d, 0);
    show(d, 19);
    show(d, 20);
    print(d.remove(19));
    show(d, 19);
}
