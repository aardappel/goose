// runtime-debug: returning plain, optional, bytes, and resizable references
// from yielding expressions stores directly into the frame slot after resume
// without pinning a C pointer temporary across the yield.
coro fn ret_plain() -> i64& yield i64 resume i64& {
    return yield 1;
}

coro fn ret_opt() -> i64? yield i64 resume i64? {
    return yield 2;
}

coro fn ret_resz() -> i64[>..]& yield i64 resume i64[>..]& {
    return yield 3;
}

coro fn ret_opt_resz() -> i64[>..]? yield i64 resume i64[>..]? {
    return yield 4;
}

coro fn ret_bytes() -> const u8[]& yield i64 resume const u8[]& {
    return yield 5;
}

coro fn ret_branch(pick: bool) -> i64& yield i64 resume i64& {
    if pick { yield 10 } else { yield 20 }
}

coro fn ret_multi(var tag: i64) -> i64, i64&, i64[>..]? yield i64 resume i64& {
    tag += 1;
    return tag, yield 100, null;
}

coro fn ret_multi_opt(first: i64&) -> i64&, i64? yield i64 resume i64? {
    return first, yield 200;
}

fn main() {
    var a = 11;
    var p = ret_plain {};
    let py, pm1 = resume(p, a);
    let _, pm2 = resume(p, a);
    var pr: i64& = result(p);
    pr += 5;
    print("plain ", py, " ", pm1, " ", pm2, " ", a);

    var b = 22;
    var o1 = ret_opt {};
    let oy1, om1 = resume(o1, b);
    let _, om2 = resume(o1, b);
    let r1 = result(o1);
    print("opt_some ", oy1, " ", om1, " ", om2, " ", if r1 != null { r1 } else { -1 });

    var o2 = ret_opt {};
    let oy2, on1 = resume(o2, null);
    let _, on2 = resume(o2, null);
    let r2 = result(o2);
    print("opt_null ", oy2, " ", on1, " ", on2, " ", r2 == null);

    var xs: i64[>..] = [1, 2];
    var rz = ret_resz {};
    let ry, rm1 = resume(rz, xs);
    let _, rm2 = resume(rz, xs);
    var rxs: i64[>..]& = result(rz);
    rxs.push(3);
    print("resz ", ry, " ", rm1, " ", rm2, " ", xs.len, " ", xs[2]);

    var ys: i64[>..] = [9];
    var or1 = ret_opt_resz {};
    resume(or1, ys);
    resume(or1, ys);
    let rys = result(or1);
    print("opt_resz_some ", if rys != null { rys.len } else { -1 });

    var or2 = ret_opt_resz {};
    resume(or2, null);
    resume(or2, null);
    let rn = result(or2);
    print("opt_resz_null ", rn == null);

    let msg: u8[] = "goose";
    var bs = ret_bytes {};
    let by, bm1 = resume(bs, msg);
    let _, bm2 = resume(bs, msg);
    print("bytes ", by, " ", bm1, " ", bm2, " ", result(bs));

    var c1 = 33;
    var c2 = 44;
    var br1 = ret_branch { true };
    let b1y, _ = resume(br1, c1);
    resume(br1, c1);
    var br2 = ret_branch { false };
    let b2y, _ = resume(br2, c2);
    resume(br2, c2);
    print("branch ", b1y, " ", result(br1), " ", b2y, " ", result(br2));

    var mval = 77;
    var m1 = ret_multi { 9 };
    let my, _ = resume(m1, mval);
    resume(m1, mval);
    mval += 3;
    let mt, mr, mo = result(m1);
    print("multi ", my, " ", mt, " ", mr, " ", mo == null, " ", m1.tag);

    var f1 = 50;
    var f2 = 60;
    var m2 = ret_multi_opt { f1 };
    let m2y, _ = resume(m2, f2);
    resume(m2, f2);
    f1 += 1;
    f2 += 2;
    let mf1, mf2 = result(m2);
    print("multi_opt ", m2y, " ", mf1, " ", if mf2 != null { mf2 } else { -1 });
}
