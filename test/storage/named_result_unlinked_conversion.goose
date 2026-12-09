// The optional link is null, so converting the returned array leaves no interior link (§§4.3, 5.2).
// A grow-shrink array receives a result of another nonfixed kind only when
// that result cannot be shrunk, and one built as the grow-shrink type itself.
struct Node { n: i64, next: Node&<u32>? }

fn unlinked() -> Node[] {
    let nodes: Node[] = [Node { n: 42 }];
    return nodes;
}

fn unlinked_growshrink() -> Node[>..<] {
    var nodes: Node[>..<] = [Node { n: 42 }, Node { n: 43 }];
    return nodes;
}

fn main() {
    var nodes: Node[>..] = unlinked();
    assert(nodes[0].n == 42);
    var shrinking = unlinked_growshrink();
    shrinking.pop();
    assert(shrinking.len == 1 && shrinking[0].n == 42);
}
