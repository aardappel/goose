// error: storing a reference rooted at up, which does not outlive the destination
// up is null at the cycle's entry and a local of the activation before at the
// back edge, which keep outlives (§7.8, §9.2).
struct Frame { n: i64 }
struct Keep { f: Frame&? }

recursive fn walk(up: Frame&?, keep: Keep&, n: i64) {
    if n == 0 { keep.f .= up; return; }
    let me = Frame { n };
    walk(me, keep, n - 1);
}

fn main() {
    var k = Keep { null };
    walk(null, k, 3);
    let f = k.f;
    if f { print(f.n); }
}
