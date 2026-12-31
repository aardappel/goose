// JSON parsed by recursive descent into one tape in text order: a container
// holds its children (spec 3.4).

import std;
import json;
import timing;
import json_input;
import json_descent;

enum Val {
    Null,
    Bool { v: bool },
    Int { v: i64 },
    Num { v: f64 },
    Str { s: const u8[:] },
    Arr { kids: Val..[] },
    Obj { members: Member[] },
}

struct Member { key: const u8[:], val: Val.. }

recursive fn elements() -> Val..[>..] {
    var out: Val..[>..] = [];
    if eat(']') { return out; }
    loop {
        out.push(value());
        if !eat(',') { break; }
    }
    guard eat(']') else { return false from parse; }
    return out;
}

recursive fn members() -> Member[>..] {
    var out: Member[>..] = [];
    if eat('}') { return out; }
    loop {
        out.push(Member { key: key(), val: value() });
        if !eat(',') { break; }
    }
    guard eat('}') else { return false from parse; }
    return out;
}

recursive fn value() -> Val.. {
    let c = next_byte();
    if c == '{' { pos++; return Val.Obj { members: members() }; }
    if c == '[' { pos++; return Val.Arr { kids: elements() }; }
    if c == '"' { return Val.Str { s: string() }; }
    if c == 't' { literal("true"); return Val.Bool { v: true }; }
    if c == 'f' { literal("false"); return Val.Bool { v: false }; }
    if c == 'n' { literal("null"); return Val.Null; }
    let n = number();
    if n.is_int { return Val.Int { v: n.int }; }
    return Val.Num { v: n.value };
}

fn parse(doc: Val..[>..]&) -> bool {
    pos = 0;
    doc.push(value());
    return next_byte() == 0;
}

recursive fn walk(v: Val..&) -> i64 {
    match v {
        Null => { return 1; },
        Bool b => { return if b.v { 3 } else { 2 }; },
        Int i => { return i.v; },
        Num n => { return n.v as! i64; },
        Str &s => { return s.s.len; },
        Arr &a => { var n = 5; for k in a.kids { n += walk(k); } return n; },
        Obj &o => { var n = 7 + o.members.len; for m in o.members { n += m.key.len + walk(m.val); } return n; },
    }
}

fn member(v: Val..?, key: const u8[:]) -> Val..? {
    guard v else { return null; }
    match v {
        Obj &o => { for m in o.members { if m.key == key { return m.val; } } },
        _ => {},
    }
    return null;
}

fn lookup(doc: Val..&) -> i64 {
    var n = 0;
    match doc {
        Arr &a => {
            for r in a.kids {
                let zip = member(member(r, "address"), "zip");
                if zip { match zip { Int i => { n += i.v; }, _ => {} } }
                let grid = member(r, "grid");
                if grid { match grid { Arr g => { n += g.kids.len; }, _ => {} } }
            }
        },
        _ => {},
    }
    return n;
}

// The document without the members named `drop`, at any depth. A container
// that holds none is not looked for: every one is built again.
recursive fn without(v: Val..&, drop: const u8[:]) -> Val.. {
    match v {
        Arr &a => { return Val.Arr { kids: elements_without(a.kids, drop) }; },
        Obj &o => { return Val.Obj { members: members_without(o.members, drop) }; },
        _ => { return copy(v); },
    }
}

recursive fn elements_without(xs: Val..[]&, drop: const u8[:]) -> Val..[>..] {
    var out: Val..[>..] = [];
    for x in xs { out.push(without(x, drop)); }
    return out;
}

recursive fn members_without(xs: Member[]&, drop: const u8[:]) -> Member[>..] {
    var out: Member[>..] = [];
    for m in xs { if m.key != drop { out.push(Member { key: m.key, val: without(m.val, drop) }); } }
    return out;
}

// What the tape takes: a tag in front of each value, a count and a size in
// front of each container's elements.
recursive fn size(v: Val..&) -> i64 {
    match v {
        Null => { return 1; },
        Bool => { return 2; },
        Int => { return 9; },
        Num => { return 9; },
        Str => { return 17; },
        Arr &a => { var n = 9; for k in a.kids { n += size(k); } return n; },
        Obj &o => { var n = 9; for m in o.members { n += 16 + size(m.val); } return n; },
    }
}

fn main() {
    generate(text);
    phase("parse", REPS) { r =>
        var doc: Val..[>..] = [];
        if parse(doc) { doc.len } else { -1 }
    };
    var doc: Val..[>..] = [];
    parse(doc);
    for v in doc {
        phase("walk", REPS) { r => walk(v) + r - r };
        phase("lookup", REPS) { r => lookup(v) + r - r };
        phase("filter", REPS) { r =>
            var less: Val..[>..] = [];
            less.push(without(v, "address"));
            less.len
        };
        let filtered = without(v, "address");
        print("check filter ", walk(filtered));
        print("bytes ", size(v), " 0");
    }
}
