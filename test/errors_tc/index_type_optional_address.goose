// error: a u32 in? nodes is a value: compare it with ==
// `.== null` tests an optional reference, and would compare an address here (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
fn main() {
    nodes.push(1);
    var m: MaybeNode = 0 as NodeId;
    print(m .== null);
}
