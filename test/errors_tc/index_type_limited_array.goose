// error: the array of an index type must be a grow-only resizable global var (nodes: T[>..]) or a fixed-size global array (nodes: T[N]), not i32[..3]
// A limited array can shrink, so it cannot back an index type (§3.11).
var nodes: i32[..3] = [1, 2, 3];
fn main() {
    let w = 0 as (u32 in nodes);
    print(w);
}
