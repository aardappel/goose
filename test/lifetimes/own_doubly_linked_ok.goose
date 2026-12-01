// A doubly linked list of owned nodes (docs/design/ownership.md 4.8): the
// forward link is `own`, the back link is a pool-relative view owned by no
// one. Built by pushing at the head, walked both ways, one node spliced out
// from under its owner and released, the rest consumed by a walk that takes
// each node's own next in the release's block, so every node is given back
// exactly once.
//
// Two refusals shape the form, both worth knowing:
//   * `f.prev .= n` -- storing a view read out of the handle `n` -- is
//     refused (§5.5); the back link is taken from the pool's storage
//     (`nodes.items[k]`) instead, which names the same slot as a
//     pool-relative offset owned by nobody, and the staleness of a stored
//     link is 4.8's conceded one.
//   * A back link that owned would give every interior node two owners,
//     which the exactly-once rule has no reading for; the walk releases a
//     node and its own next's chain, and a second owned back into it would
//     have to be consumed twice.
import slot_pool;

struct Node {
    key: i64,
    next: own Node&<u32 in nodes.items>?,   // owns the rest of the list from here
    prev: Node&<u32 in nodes.items>?,       // borrows back: names the slot, owns nothing
}

var nodes = slot_pool<Node> {};

fn free_list(h: own Node?) {
    var cur: own Node? = h;
    while cur {
        var rest: own Node? = null;
        nodes.release(cur) { rest .= take(it.next); };
        cur .= rest;
    }
}

fn main() {
    var head: own Node? = null;
    for i in 1..6 {
        // The literal moves the old head's handle into the new node's own
        // next field: the build writes no own field after construction.
        let n = nodes.take(Node { key: i, next: head });
        // The back link is taken from the pool's storage, not from the
        // handle: the build takes slots in order, so the node with key i
        // sits at index i - 1.
        let f .= n.next;
        if f { f.prev .= nodes.items[i - 1]; }
        head .= n;
    }

    // Plain views for walking: the owned links read as borrows.
    var w: Node&<u32 in nodes.items>? = null;
    var t: Node&<u32 in nodes.items>? = null;
    var nx: Node&<u32 in nodes.items>? = null;
    w .= head;
    guard head;
    t .= head;
    nx .= t.next;
    while nx { t .= nx; nx .= t.next; }     // t ends as the tail

    print("forward:");
    while w { print(" ", w.key); w .= w.next; }
    print("\n");
    print("back:");
    while t { print(" ", t.key); t .= t.prev; }
    print("\n");

    // Splice the node with key 3 out from under its owner and release it.
    var m: Node&<u32 in nodes.items>? = null;
    m .= head;
    while m {
        if m.key != 3 { m .= m.next; continue; }
        let p .= m.prev;
        if p {
            var keep: own Node? = take(p.next);   // node 3's handle; p.next now empty
            var s: own Node? = null;
            if keep {
                // The release's block takes the owned next out, so the node
                // dies with nothing it owns, and the subtree moves to s.
                nodes.release(keep) { s .= take(it.next); };
            }
            if s { s.prev .= p; }                 // node 2 borrows back to node 4
            p.next .= s;                          // only then does node 4 take node 2 over
        }
        break;
    }

    w .= head;
    print("after the splice:");
    while w { print(" ", w.key); w .= w.next; }
    print("\n");
    t .= head;
    nx .= t.next;
    while nx { t .= nx; nx .= t.next; }     // to the tail again
    print("back:");
    while t { print(" ", t.key); t .= t.prev; }
    print("\n");
    print("live ", nodes.items.len - nodes.free_slots.len, " of ", nodes.items.len, "\n");
    free_list(head);
    print("live ", nodes.items.len - nodes.free_slots.len, " of ", nodes.items.len, "\n");
}
