// runtime-debug: a suspending `for` over relative-reference elements decodes
// each link on resume, including self-relative links in a split frame object
// (`splitrelroot`) and nullable `in pool` links.
struct Node { v: i64 }
var pool: Node[>..] = [];

struct SplitHolder {
    a:     i64,
    b:     i64,
    links: (i64&<u64>)[>..],
}

coro fn walk_split(h: const SplitHolder&) yield i64 {
    for p in h.links {
        yield p;
    }
}

coro fn walk_pool(links: const (Node&<u32 in pool>?)[>..]&) yield i64 {
    for n in links {
        yield if n != null { n.v } else { -1 };
    }
}

fn main() {
    var h = SplitHolder { a: 10, b: 25, links: [] };
    h.links.push(h.b);
    h.links.push(h.a);
    var s = walk_split { h };
    loop {
        let v, more = resume(s);
        if !more { break; }
        print(v);
    }

    pool.push(Node { v: 40 });
    pool.push(Node { v: 50 });
    var plinks: (Node&<u32 in pool>?)[>..] = [pool[1], null, pool[0]];
    var p = walk_pool { plinks };
    loop {
        let v, more = resume(p);
        if !more { break; }
        print(v);
    }
}
