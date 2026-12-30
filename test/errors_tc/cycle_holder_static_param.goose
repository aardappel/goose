// error: returning a reference rooted in local, which dies with this function
// The entry call gives `h` static data, and the back edge a view of this
// activation's `local`, so what that call returns may hold the view: its
// result may only be passed down (§7.8), not returned.
struct Fragment { text: const u8[:] }

recursive fn pass(h: Fragment, n: i64) -> Fragment {
    if n == 0 { return h; }
    let local: u8[3] = [97, 98, 99];
    let r = pass(Fragment { text: local[..] }, n - 1);
    return r;
}

fn main() {
    print(pass(Fragment { text: "x" }, 2).text);
}
