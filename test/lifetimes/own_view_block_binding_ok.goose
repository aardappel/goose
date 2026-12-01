// A block body binds a captured local to a view of a captured handle: not a
// store of a handle's view (§5.5). The binding is the block's binding, in
// storage the captured variable's activation owns and whose consume scan
// judges every later use (the "cannot release h while w is still used" of
// own_view_block_binding_used_after.goose); fields and globals take no
// stored views.
import slice_pool;
var pool = slice_pool<u8> {};
var src: u8[8] = ['a','b','c','d','e','f','g','h'];
fn pick<F: fn() -> i64>() -> i64 { return F(); }
fn main() {
    let h: own u8[:] = pool.take_slice(4);
    var w: u8[:] = h;
    let t = pick() { w = h[..2]; 0 };
    print(t, " ", w.len);
    pool.release(h);
}
