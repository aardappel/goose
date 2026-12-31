// Trees built in place by recursive functions (§3.4, §7.8): a T[] of the
// type's own holds its elements inline, a named result grows at the slot the
// call's result goes to, and an exit out of a half-built element leaves the
// arrays around it as they were.
import std;

enum Json {
    Null,
    Bool { v: bool },
    Num { v: f64 },
    Str { s: u8[varint] },
    Arr { children: Json..[] },
    Obj { members: Member[] },
}
struct Member { key: u8[varint], val: Json.. }

struct Reader { text: const u8[:], at: i64 }

fn peek(r: Reader&) -> u8 { return if r.at < r.text.len { r.text[r.at] } else { 0 }; }

fn text_token(r: Reader&) -> u8[>..] {
    var out: u8[>..] = [];
    r.at++;
    while peek(r) != '"' {
        guard peek(r) != 0 else { return false from parse; }
        out.push(peek(r));
        r.at++;
    }
    r.at++;
    return out;
}

fn eat(r: Reader&, c: u8) -> bool {
    if peek(r) == c { r.at++; return true; }
    return false;
}

fn number(r: Reader&) -> f64 {
    guard peek(r) >= '0' && peek(r) <= '9' else { return false from parse; }
    var v = 0.0;
    while peek(r) >= '0' && peek(r) <= '9' { v = v * 10.0 + (peek(r) - '0'); r.at++; }
    return v;
}

recursive fn value(r: Reader&) -> Json.. {
    match peek(r) {
        '[' => {
            r.at++;
            return Json.Arr { children: build<Json..>() { c =>
                while !eat(r, ']') { c.push(value(r)); eat(r, ','); }
            } };
        },
        '{' => {
            r.at++;
            return Json.Obj { members: build<Member>() { m =>
                while !eat(r, '}') {
                    m.push(Member { key: text_token(r), val: member_value(r) });
                    eat(r, ',');
                }
            } };
        },
        '"' => { return Json.Str { s: text_token(r) }; },
        'n' => { r.at += 4; return Json.Null; },
        't' => { r.at += 4; return Json.Bool { v: true }; },
        _ => { return Json.Num { v: number(r) }; },
    }
}

recursive fn member_value(r: Reader&) -> Json.. { r.at++; return value(r); }

// Text that is no JSON leaves the document without the value begun.
fn parse(text: const u8[:], doc: Json..[>..]&) -> bool {
    var r = Reader { text: text, at: 0 };
    doc.push(value(r));
    return true;
}

struct Node { v: i32, kids: Node[] }

// A named variable array keeps its prefix during the recursive call, even
// where the caller asks for its elements alone.
recursive fn row(d: i32) -> Node[varint] {
    let result: Node[varint] = [Node { v: d, kids: if d > 0 { row(d - 1) } else { [] } }];
    return result;
}

recursive fn kids(depth: i32, n: i32) -> Node[] {
    var out: Node[>..] = [];
    for i in 0..n { out.push(node(depth - 1, i)); }
    return out;
}
recursive fn node(depth: i32, v: i32) -> Node {
    if depth == 0 { return Node { v: v, kids: [] }; }
    return Node { v: v, kids: kids(depth, 2) };
}

// Runs of its own result appended to its result.
recursive fn flat(n: i32) -> i32[>..] {
    var out: i32[>..] = [n];
    if n > 0 { out.append(flat(n - 1)); out.append(flat(n - 1)); }
    return out;
}

// A field written once the children are there; a varint count that outgrows
// the byte in front of the elements.
struct Tot { v: i32, total: i32, kids: Tot[varint] }
recursive fn tots(depth: i32) -> Tot[>..] {
    var out: Tot[>..] = [];
    if depth == 0 { return out; }
    for i in 0..200 {
        let t = out.push(Tot { v: i as! i32, total: 0, kids: if i == 7 { tots(depth - 1) } else { [] } });
        var s = t.v;
        for k in t.kids { s += k.total; }
        t.total = s;
    }
    return out;
}

// Left from inside a value under construction, by a loop and by a return
// that passes several calls.
recursive fn skips(d: i32) -> Node[>..] {
    var out: Node[>..] = [];
    for i in 0..5 {
        out.push(Node { v: i as! i32, kids: {
            if i == 1 { continue; }
            if i == 3 { break; }
            if d > 0 { skips(d - 1) } else { [] }
        } });
    }
    return out;
}
recursive fn go(d: i32, bad: i32) -> Node {
    if d == bad { return Node { v: -1, kids: [] } from top; }
    if d == 0 { return Node { v: 0, kids: [] }; }
    return Node { v: d, kids: build<Node>() { c =>
        c.push(Node { v: 10 * d, kids: [] });
        c.push(go(d - 1, bad));
        c.push(Node { v: 11 * d, kids: [] });
    } };
}
fn top(d: i32, bad: i32) -> Node { return go(d, bad); }

// Two arrays of the type in one, several count widths, and values of both
// directions of a pair of types.
struct Tree { name: u8[varint], left: Tree[varint], mid: i64, right: Tree[u16] }
recursive fn tree(d: i64) -> Tree {
    return Tree {
        name: str("n", d), left: if d > 0 { [tree(d - 1)] } else { [] },
        mid:  d * 7, right: if d > 1 { [tree(d - 2), tree(d - 2)] } else { [] },
    };
}
recursive fn count(t: Tree&) -> i64 {
    var n = 1;
    for x in t.left { n += count(x); }
    for x in t.right { n += count(x); }
    return n;
}

enum Stmt { Block { body: Stmt..[] }, Let { name: u8[varint], e: Expr.. }, Rows { rows: Stmt..[][] } }
enum Expr { Lit { v: i64 }, Sum { parts: Expr..[] }, Do { body: Stmt..[varint] } }
recursive fn st(d: i64) -> Stmt.. {
    if d == 0 { return Stmt.Let { name: "z", e: Expr.Lit { v: 0 } }; }
    if d % 2 == 0 { return Stmt.Rows { rows: [[st(d - 1)], [], [st(0), st(d - 2)]] }; }
    return Stmt.Block { body: [st(d - 1), Stmt.Let { name: "e", e: ex(d - 1) }] };
}
recursive fn ex(d: i64) -> Expr.. {
    if d == 0 { return Expr.Lit { v: 5 }; }
    return Expr.Sum { parts: [Expr.Lit { v: d }, Expr.Do { body: [st(d - 1)] }] };
}

// Results of one array kind returned as another through a cycle.
recursive fn outer(n: i64) -> u8[>..] { if n == 0 { return "end"; } return inner(n - 1); }
recursive fn inner(n: i64) -> u8[] { if n == 0 { return "x"; } return outer(n - 1); }
recursive fn a(n: i64) -> i64[varint] { if n == 0 { return []; } return b(n - 1); }
recursive fn b(n: i64) -> i64[u16] { if n == 0 { return [n, 7]; } if n == 3 { return [n, n]; } return a(n - 1); }

// Another array grown on the way.
recursive fn logged(d: i32, log: i32[>..]&) -> Node[>..], bool {
    var out: Node[>..] = [];
    log.push(d);
    for i in 2 { if d > 0 { out.push(Node { v: d, kids: only(d - 1, log) }); log.push(-d); } }
    return out, d > 1;
}
recursive fn only(d: i32, log: i32[>..]&) -> Node[] {
    log.push(100 + d);
    if d <= 0 { return []; }
    return [Node { v: d, kids: only(d - 1, log) }];
}

struct T<K> { k: K, kids: T<K>[] }
recursive fn gen<K>(k: K, d: i32) -> T<K> {
    if d == 0 { return T<K> { k: k, kids: [] }; }
    return T<K> { k: k, kids: [gen(k, d - 1)] };
}

// The tree as the tail of a struct, grown over time by whole subtrees.
struct Doc { title: u8[varint], count: i64, roots: Node[>..] }

fn main() {
    var doc: Json..[>..] = [];
    print(parse("[1,2,[3,null,{\"ab\":[],\"c\":\"def\"}],true,{\"x\":{\"y\":[[[7]]]}}]", doc));
    print(parse("[1,[2,{\"a\":[3,?]}]]", doc), " ", doc.len);
    print(parse("[[\"open", doc), " ", doc.len);
    print(parse("{\"k\":[]}", doc), " ", doc.len);
    print(doc);
    print(node(2, 1));
    print(flat(3));
    let t = tots(3);
    var s = 0;
    for x in t { s += x.total; }
    print(t.len, " ", s);
    print(skips(1));
    var all: Node[>..] = [];
    all.push(top(3, 9));
    all.push(top(3, 1));
    all.push(top(1, 9));
    print(all);
    let v = tree(3);
    print(v);
    print(count(v), " ", v == tree(3), " ", v == tree(2));
    print(st(4));
    print(outer(5), " ", outer(4), " ", a(6), " ", a(5), " ", a(4), " ", a(1));
    var log: i32[>..] = [];
    let n, deep = logged(2, log);
    print(n, " ", deep, " ", log);
    print(gen(1, 2), " ", gen("ab"[0], 1));
    var d = Doc { title: "hello", count: 0, roots: [] };
    for i in 0..3 { d.roots.push(node(i as! i32, 5)); d.count++; }
    d.roots.append(kids(1, 2));
    print(d);
    var rows: Node[>..] = [];
    rows.append(row(2));
    rows.append(row(0));
    print(rows, " ", row(1));
}
