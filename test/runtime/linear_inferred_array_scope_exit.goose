struct Buf { n: i64 }
struct Task { buf: linear Buf? }
trusted fn release(b: linear Buf?) {}

fn drain(tasks: Task[>..]&) {
    while tasks.len > 0 {
        var t = tasks.pop();
        release(take(t.buf));
    }
}

fn deferred() {
    for i in 2 {
        var first = [];
        var second = [];
        first.push(Task {});
        second.push(Task {});
        defer drain(first);
        defer drain(second);
        if i == 0 { continue; }
    }
}

fn fill(drain: bool) {
    var tasks = [];
    tasks.push(Task {});
    if drain {
        var t = tasks.pop();
        release(take(t.buf));
    }
    print("leaving with ", tasks.len);
    return;
}

fn main() {
    deferred();
    fill(true);
    fill(false);
    print("not reached");
}
