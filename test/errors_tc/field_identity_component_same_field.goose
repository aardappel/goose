// error: cannot call clear_len: it may shrink
// error: while s is still used
// As same_type in shrink_through_struct_component, with s viewing W's own
// pair, which the clear frees (§5.1).
struct Pair { tag: u8, arr: u8[>..] }
root struct W { pair: Pair }
root struct Source { pair: Pair }
struct View { w: W&, src: Source& }

fn clear_len(w: W&, s: const u8[:]) -> i64 {
    w.pair.arr.clear();
    return s.len;
}

fn transfer(v: View&) -> i64 {
    return clear_len(v.w, v.w.pair.arr[..]);
}

fn main() {
    var w = W { Pair { 0, [1] } };
    var source = Source { Pair { 0, [2, 3] } };
    var v = View { w: w, src: source };
    print(transfer(v), " ", w.pair.arr.len);
}
