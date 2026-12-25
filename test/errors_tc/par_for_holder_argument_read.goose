// error: peek reads through a reference or slice loaded out of storage, into a
// What a function reads through the references its argument holds, the
// body reads at the call (§11.3): a[i + 1], while another iteration writes
// it.
struct Holder { s: const i64[:] }

fn peek(h: Holder, k: i64) -> i64 { return h.s[k]; }

fn main() {
    var a: i64[>..] = [1, 2, 3, 4];
    let h = Holder { s: a };
    par for i in 4 { a[i] = peek(h, (i + 1) % 4) + 1; }
    print(a);
}
