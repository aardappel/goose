// warning: the final write to c.n is never read: the parameter holds a copy of a
// warning: the final write to dst.n is never read: the parameter holds a copy of a
// warning: the final write to c.n is never read: the parameter holds a copy of h
// Only a final write to a field of an implicit fixed-size copy (#166).
struct Counter { n: i64 }
struct View { n: i64& }
coro fn tick(var n: i64) yield i64 { yield n; }
struct Task { n: i64, frame: tick }

fn inc(c) { c.n++; }
fn reset(dst) { dst.n = 0; }
fn typed(c: Counter) { c.n++; }
fn read(c) -> i64 { c.n++; c.n }
fn later(c) { defer print(c.n); c.n++; }
fn pair() -> i64, i64 { return 1, 2; }
fn unpack(c) { var n = 0; c.n, n = pair(); }
fn apply<F>() -> i64 {
    var h = Counter { 0 };
    F(h);
    return h.n;
}

fn main() {
    var a = Counter { 2 };
    inc(a);
    reset(a);
    print(apply() { c => c.n += 1; 0 });

    // References, explicit copies, typed parameters, writes observed at
    // return or in a defer, and multiple assignments are not diagnosed.
    inc(&a);
    inc(copy(a));
    typed(a);
    print(read(a));
    later(a);
    unpack(a);
    print(apply() { held => defer print(held.n); held.n += 1; 0 });
    var n = 8;
    let view = View { n };
    inc(view);
    // Do not settle coroutine layout for a warning.
    var frame = tick { 1 };
    inc(frame);
    var task = Task { 0, frame };
    inc(task);
    print(n);
    print(a.n);
}
