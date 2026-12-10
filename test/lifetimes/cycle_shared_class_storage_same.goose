// xfail: typecheck cannot call f: it may shrink plain while s is still used, and s may refer into plain
// The back edge passes a, b and tag h.w's storage again, so b leads to w.arr on
// every call, never to plain, which s views. The class's references disagree
// on the storage it stands for, so as in cycle_shared_class_storage the clear
// may be of any array, plain among them (§5.1, §7.8).
struct Wrap { tag: u8, arr: u8[>..] }
struct Holder { w: Wrap& }

recursive fn f(a: Wrap&, b: u8[>..]&, tag: u8&, h: Holder&, s: const u8[:], n: i64) -> i64 {
    if n > 0 {
        return f(h.w, h.w.arr, h.w.tag, h, s, n - 1);
    } else {
        b.clear();
        return s.len;
    }
}

fn main() {
    var w = Wrap { tag: 0, arr: [1] };
    var plain: u8[>..] = [3];
    var h = Holder { w: w };
    print(f(w, w.arr, w.tag, h, plain[..], 1));
}
