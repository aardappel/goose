// error: cannot pop a
fn bad(c: bool) {
    var a: i64[>..<] = [10, 20];
    let r = &a[0];
    block {
        let _ = a.pop();
        if c { break; }
        return;
    }
    print(r);
}

fn main() {
    bad(true);
}
