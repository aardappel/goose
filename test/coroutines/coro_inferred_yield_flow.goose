// runtime-debug: inferring a coroutine's yield type from its first yield
// rewinds flow before rechecking the expression against the inferred type, so
// linear consumption and definite assignment inside it are checked once.
struct Buf { n: i64 }
var bufs: Buf[>..] = [];
trusted fn buf_take(n: i64) -> linear Buf& { return bufs.push(Buf { n: n }); }
trusted fn buf_release(b: linear Buf&) { print("free ", b.n); }

coro fn consume_in_yield() -> i64 {
    let b = buf_take(7);
    yield block { buf_release(b); break 7; };
    return 1;
}

coro fn assign_let_in_yield() -> i64 {
    let x: i64;
    yield block { x = 42; break x; };
    return x;
}

fn main() {
    var c1 = consume_in_yield {};
    let v1, m1 = resume(c1);
    let _, m1_end = resume(c1);
    print("c1 ", v1, " ", m1, " ", m1_end, " ", result(c1));

    var c2 = assign_let_in_yield {};
    let v2, m2 = resume(c2);
    let _, m2_end = resume(c2);
    print("c2 ", v2, " ", m2, " ", m2_end, " ", result(c2));
}
