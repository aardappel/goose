// JSON parsed by the standard library's json::parse: one loop with a stack of
// open containers, into the pool of linked nodes json_linked.goose builds.

import std;
import json;
import timing;
import json_input;
import json_walk;

// Global, as `less` of json_walk.goose may view them.
var doc:     json::Node[>..] = [];
var decoded: u8[>..]         = [];

fn main() {
    generate(text);
    phase("parse", REPS) { r =>
        var nodes: json::Node[>..] = [];
        var bytes: u8[>..]         = [];
        let root, err = json::parse(text[..], nodes, bytes);
        if root { 1 } else { -1 }
    };
    let root, err = json::parse(text[..], doc, decoded);
    guard root else { abort(err); }
    linked_phases(root);
    print("bytes ", doc.len * NODE_BYTES, " 0");
}
