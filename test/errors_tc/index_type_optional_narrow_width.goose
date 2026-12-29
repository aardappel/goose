// error: an optional index of a grow-only array is a u32 or a u64
// The array may grow until every u16 is an index, and none is left for null (§3.11).
var nodes: i32[>..] = [];
type NodeId = u32 in nodes;
type MaybeNode = u32 in? nodes;
var link: u16 in? nodes = null;
fn main() { print(link); }
