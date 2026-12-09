// trim_memory may discard the page of a slot a link still names, which then
// reads as zeros: a value of every type a link here points at (§§1.2, 5.1).
import os;

struct Node { v: i64, next: Node&<u32>? }

fn main() {
    var nodes: Node[>..] = [Node { v: 1 }];
    for i in 4000 { nodes.push(Node { v: 7 }); }
    nodes[0].next .= nodes[3999];
    nodes.pop_n(3999);
    assert(trim_memory());
    let after .= nodes[0].next;
    if after { print(after.v == 0 || after.v == 7); }
    for i in 4000 { nodes.push(Node { v: 99 }); }
    let again .= nodes[0].next;
    if again { print(again.v); }
}
