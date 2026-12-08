// error: yield cannot leave the body of a par for
// An iteration runs where and when the pool runs it, on a thread with no
// coroutine frame to suspend (§11.3).
coro fn rows(xs: const i64[:], out: i64[:]) -> i64 yield i64 resume i64 {
    assert(out.len == xs.len);
    par for &o, i in out {
        o = xs[i] * 2;
        yield xs[i];
    }
    return 0;
}

fn main() {
    var a: i64[>..] = [1, 2, 3];
    var b: i64[>..] = [0, 0, 0];
    let r = rows(a, b);
    let v, more = resume(r, 0);
    print(v, " ", more, " ", b);
}
