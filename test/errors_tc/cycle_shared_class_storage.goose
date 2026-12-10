// error: cannot call f: it may shrink plain while s is still used
// a and b share a class at the cycle's entry, where b is a.arr, and the back
// edge passes b another array, which the base case clears while s views it. The
// class's references disagree on the storage it stands for, so no bound type
// rules s out (§5.1, §7.8).
struct Wrap { extra: u8[1], arr: u8[>..] }
struct Box { r: u8[>..]& }
struct Holder { u: u8[>..]& }

recursive fn f(a: Wrap&, b: u8[>..]&, hb: Box, h: Holder&, s: const u8[:], n: i64) -> u8 {
    if n > 0 {
        return f(a, h.u, Box { b }, h, s, n - 1);
    } else {
        b.clear();
        return s[0];
    }
}

fn main() {
    var w = Wrap { extra: [0], arr: [1, 2] };
    var plain: u8[>..] = [3, 4];
    var h = Holder { u: plain };
    print(f(w, w.arr, Box { w.arr }, h, plain[..], 1));
}
