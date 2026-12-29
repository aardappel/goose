// Bounds-check elimination across inlined bodies that still call a nested
// function: the call's effects land on the copies of the variables they name,
// also where the nested function reaches an array through a reference and the
// array itself is not captured, and where a call to it inlined later.

root struct Box {
    a: i64[>..<] = [],
}

inline fn captured_alias(read: bool) -> i64 {
    var items: i64[>..<] = [10, 20, 30];
    let alias = items;
    fn pop_one() -> i64, i64 {
        alias.pop();
        return 0, 0;
    }
    let n = items.len;
    let _, _ = pop_one();
    if read { return items[n - 1]; } // bce:keep
    return items.len;
}

fn alias_inside(k: i64, read: bool) -> i64 {
    var items: i64[>..<] = [10, 20, 30];
    fn pop_one(k: i64) {
        let alias = items;
        var acc = k;
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc != -1 { alias.pop(); }
    }
    let n = items.len;
    if k > 0 { pop_one(k); }
    if k > 1 { pop_one(k + 1); }
    if read { return items[n - 1]; } // bce:keep
    return items.len;
}

inline fn component(read: bool) -> i64 {
    var box = Box {};
    for i in 8 { box.a.push(i); }
    fn shrink() {
        let alias = box.a;
        if alias.len > 0 && alias.len < 50 { alias.pop(); }
    }
    let n = box.a.len;
    shrink();
    shrink();
    shrink();
    shrink();
    shrink();
    if read { return box.a[n - 1]; } // bce:keep
    return box.a.len;
}

fn main() {
    var flags: i64[>..] = [1];
    let read = flags.len == 2;
    var t = 0;
    for i in 2 { t += alias_inside(i + 2, read); }
    for _ in 1 { t += component(read) * 100; }
    print(captured_alias(read), " ", t);
}
