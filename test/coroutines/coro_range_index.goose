// runtime-debug: a write through the index binding affects one iteration (§6.5).
fn set(i: i64&) { i = 17; }

coro fn walk() yield i64 {
    for x, i in -2..1 {
        yield i;
        set(i);
        yield i;
        continue;
    }
    for x, i in 3 {
        yield i;
        set(i);
    }
}

fn main() {
    var f = walk {};
    loop {
        let i, more = resume(f);
        if !more { break; }
        print(i);
    }
}
