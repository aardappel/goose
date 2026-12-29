// runtime-debug: a compound assignment reads the old value before its RHS (§2).
coro fn update() -> i64 yield i64 resume i64 {
    var x = 2;
    x += yield { x = 9; 1 };
    x *= {
        let a = yield x;
        let b = yield a;
        x = 7;
        a + b
    };
    return x;
}

fn main() {
    var f = update {};
    let a, more = resume(f, 0);
    let b, next = resume(f, 3);
    var copy_f = f;
    let c, again = resume(f, 1);
    resume(f, 3);
    resume(copy_f, 2);
    resume(copy_f, 3);
    print(a, " ", b, " ", c, " ", result(f), " ", result(copy_f));
}
