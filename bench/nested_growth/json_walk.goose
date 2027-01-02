// What json_nested.goose does with its tree, for json::Node's.

import json;
import timing;
import json_input;

// What a json::Node takes: two links, a key, and a tagged value.
let NODE_BYTES = 48;

recursive fn walk(v: json::Node&) -> i64 {
    match v.val {
        Null => { return 1; },
        Bool b => { return if b.v { 3 } else { 2 }; },
        Int i => { return i.v; },
        Num n => { return n.v as! i64; },
        Str s => { return s.s.len; },
        Arr => { var n = 5; json::each(v) { k => n += walk(k); }; return n; },
        Obj o => { var n = 7 + o.count; json::each(v) { m => n += m.key.len + walk(m); }; return n; },
    }
}

fn lookup(doc: json::Node&) -> i64 {
    var n = 0;
    json::each(doc) { r =>
        let zip, ok = json::as_i64(json::member(json::member(r, "address"), "zip"));
        n += zip;
        let grid = json::member(r, "grid");
        if grid { match grid.val { Arr g => { n += g.count; }, _ => {} } }
    };
    return n;
}

// The document without the members named `drop`, at any depth, in another
// pool.
var less: json::Node[>..] = [];

recursive fn without(n: json::Node&, drop: const u8[:]) -> json::Node& {
    let c .= less.push(json::Node { next: null, first: null, key: "", val: json::Value.Null });
    c.key = n.key;
    c.val = n.val;
    var last: json::Node? = null;
    var k = n.first;
    var count = 0;
    while k {
        if k.key != drop {
            let kept .= without(k, drop);
            if last { last.next .= kept; } else { c.first .= kept; }
            last .= kept;
            count++;
        }
        k .= k.next;
    }
    match n.val { Obj => { c.val = json::Value.Obj { count }; }, _ => {} }
    return c;
}

fn linked_phases(root: json::Node&) {
    phase("walk", REPS) { r => walk(root) + r - r };
    phase("lookup", REPS) { r => lookup(root) + r - r };
    phase("filter", REPS) { r => less = []; without(root, "address"); 1 };
    print("check filter ", walk(less[0]));
}
