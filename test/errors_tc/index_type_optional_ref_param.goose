// error: only a local is narrowed by a test: bind `m` to a local
// The variable behind a reference is not followed (§3.8).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn show(m: MaybeNode&) { if m { print(nodes[m]); } }
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    show(m);
}
