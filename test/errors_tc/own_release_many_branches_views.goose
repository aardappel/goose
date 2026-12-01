// error: storing a view read from own handle
// Five handles joined one binding saturate that binding's mark past four
// answers, and the rebind on the `k == 9` path empties the only copy the
// checker had: the join must keep samples to name the store's handle, and
// the store is refused as any store of a handle's view is (§5.5).
import slice_pool;
struct Holder { v: u8[:] }
var bytes = slice_pool<u8> {};
var hs: Holder[>..] = [];
let src: u8[4] = ['a', 'b', 'c', 'd'];
fn go(k: i64) {
    let s1 = bytes.take_slice(1);
    let s2 = bytes.take_slice(1);
    let s3 = bytes.take_slice(1);
    let s4 = bytes.take_slice(1);
    let s5 = bytes.take_slice(1);

    var r: u8[:] = src[..0];
    if k == 1 { r = s1; } else if k == 2 { r = s2; } else if k == 3 { r = s3; } else if k == 4 { r = s4; } else { r = s5; }
    if k == 9 { r = src[1..]; }
    hs.push(Holder { v: r });
    bytes.release(s1);
    bytes.release(s2);
    bytes.release(s3);
    bytes.release(s4);
    bytes.release(s5);
}
fn main() { go(1); }
