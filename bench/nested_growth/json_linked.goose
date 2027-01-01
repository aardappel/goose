// The parser of json_nested.goose, into a pool of nodes linked first child
// and next sibling, json::Node's shape.

import std;
import json;
import timing;
import json_input;
import json_descent;
import json_walk;

var doc: json::Node[>..] = [];

// The children of a container whose opening bracket has been read, linked:
// the first of them, and how many there are.
recursive fn children(close: u8) -> json::Node?, i64 {
    if eat(close) { return null, 0; }
    let first .= value(close == '}');
    var last .= first;
    var n = 1;
    while eat(',') {
        let node .= value(close == '}');
        last.next .= node;
        last .= node;
        n++;
    }
    guard eat(close) else { return false from parse; }
    return first, n;
}

recursive fn value(member: bool) -> json::Node& {
    let k = if member { key() } else { "" };
    let c = next_byte();
    if c == '{' {
        pos++;
        let node .= doc.push(json::Node { next: null, first: null, key: k, val: json::Value.Null });
        let first, n = children('}');
        node.first .= first;
        node.val = json::Value.Obj { count: n };
        return node;
    }
    if c == '[' {
        pos++;
        let node .= doc.push(json::Node { next: null, first: null, key: k, val: json::Value.Null });
        let first, n = children(']');
        node.first .= first;
        node.val = json::Value.Arr { count: n };
        return node;
    }
    return doc.push(json::Node { next: null, first: null, key: k, val: leaf(c) });
}

fn leaf(c: u8) -> json::Value {
    if c == '"' { return json::Value.Str { s: string() }; }
    if c == 't' { literal("true"); return json::Value.Bool { v: true }; }
    if c == 'f' { literal("false"); return json::Value.Bool { v: false }; }
    if c == 'n' { literal("null"); return json::Value.Null; }
    let n = number();
    if n.is_int { return json::Value.Int { v: n.int }; }
    return json::Value.Num { v: n.value };
}

fn parse() -> bool {
    pos = 0;
    doc = [];
    value(false);
    return next_byte() == 0;
}

fn main() {
    generate(text);
    phase("parse", REPS) { r => if parse() { 1 } else { -1 } };
    linked_phases(doc[0]);
    print("bytes ", doc.len * NODE_BYTES, " 0");
}
