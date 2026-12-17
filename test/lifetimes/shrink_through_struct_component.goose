// A shrink of the array in a root struct's field that is an ordinary struct
// (Pair), while a view of another root struct's field is still used, both
// reached through one struct of references (§5.1, §9.2). Each function is a
// case of its own, which main runs in order.
struct Pair { tag: u8, arr: u8[>..] }
root struct W { pair: Pair }

// component: clear_len clears the array in a W's pair field while s views a
// Source's text (§5.1, §9.2).
root struct Source { text: u8[>..] }
struct View { w: W&, src: Source& }

fn component_clear_len(w: W&, s: const u8[:]) -> i64 {
    w.pair.arr.clear();
    return s.len;
}

fn component_transfer(v: View&) -> i64 {
    return component_clear_len(v.w, v.src.text[..]);
}

fn component() {
    var w = W { Pair { 0, [1] } };
    var source = Source { text: [2] };
    var v = View { w: w, src: source };
    print(component_transfer(v), " ", w.pair.arr.len);
}

// same_type: As component, with the Source holding a Pair too: s views the
// Source's pair, and the clear frees W's (§5.1, §9.2, #464).
root struct PairSource { pair: Pair }
struct PairView { w: W&, src: PairSource& }

fn same_type_clear_len(w: W&, s: const u8[:]) -> i64 {
    w.pair.arr.clear();
    return s.len;
}

fn same_type_transfer(v: PairView&) -> i64 {
    return same_type_clear_len(v.w, v.src.pair.arr[..]);
}

fn same_type() {
    var w = W { Pair { 0, [1] } };
    var source = PairSource { Pair { 0, [2, 3] } };
    var v = PairView { w: w, src: source };
    print(same_type_transfer(v), " ", w.pair.arr.len);
}

fn main() {
    component();
    same_type();
}
