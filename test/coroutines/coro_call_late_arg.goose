// runtime-debug: calling a coroutine inside a loop whose body is rechecked
// (e.g. through a generic coroutine) with a local referenced only in a 1st,
// 2nd, 3rd or UFCS argument, plus earlier-arg shrink and temporary-arg cases
// (issue #525).

var bytes: u8[16] = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16];
var buf: u8[>..] = [10, 20, 30, 40, 50];

fn shrink_buf() -> i64 {
    buf.pop();
    buf.len
}

coro fn leaf1(data: const u8[:], n: i64) yield i64 {
    yield data.len * 10 + n;
}

coro fn leaf2(n: i64, data: const u8[:]) yield i64 {
    yield data.len + n;
}

coro fn leaf3(a: i64, b: i64, data: const u8[:]) yield i64 {
    let head = data[0] as i64;
    yield a + b + data.len + head;
}

coro fn leaf_num(a: i64, b: i64) yield i64 {
    yield a * 100 + b;
}

coro fn leaf_ret(n: i64, data: const u8[:]) -> i64 yield i64 {
    yield data.len + n;
    data[0] + n
}

coro fn child_pos1() yield i64 {
    var i = 0;
    loop {
        if i >= 2 { break; }
        let b = bytes[..];
        leaf1(b[..3], i);
        i += 1;
    }
}

coro fn child_pos2() yield i64 {
    var i = 0;
    loop {
        if i >= 2 { break; }
        let b = bytes[..];
        leaf2(i + 1, b[..4]);
        i += 1;
    }
}

coro fn child_pos3() yield i64 {
    var i = 0;
    loop {
        if i >= 2 { break; }
        let b = bytes[..];
        leaf3(10, i, b[2..7]);
        i += 1;
    }
}

coro fn child_ufcs() yield i64 {
    var i = 0;
    loop {
        if i >= 2 { break; }
        let b = bytes[..];
        (i + 2).leaf2(b[..5]);
        i += 1;
    }
}

coro fn child_shrink_before_borrow() yield i64 {
    leaf2(shrink_buf(), buf[..]);
}

coro fn child_ufcs_shrink_before_borrow() yield i64 {
    shrink_buf().leaf2(buf[..]);
}

coro fn child_live_after_expr() yield i64 {
    var i = 0;
    loop {
        if i >= 2 { break; }
        let b = bytes[i..i + 5];
        let r = leaf_ret(1, b[..4]) + b.len;
        yield r;
        i += 1;
    }
}

coro fn child_outer_loop_local() yield i64 {
    let b = bytes[2..8];
    var i = 0;
    loop {
        if i >= 2 { break; }
        leaf2(i, b[..4]);
        i += 1;
    }
}

coro fn child_temp_and_local_ref(x: i64) yield i64 {
    var k = 0;
    loop {
        if k >= 2 { break; }
        var local_arr: u8[8] = [0; 8];
        let s = local_arr[..];
        leaf_num(str(x + k).len, s[..4].len);
        k += 1;
    }
}

coro fn child_unmodified_loop() yield i64 {
    loop {
        let b = bytes[..];
        leaf2(1, b[..4]);
    }
}

coro fn child_unmodified_ufcs() yield i64 {
    loop {
        let b = bytes[..];
        (2).leaf2(b[..4]);
    }
}

coro fn pass<A>(var a: A) yield i64 {
    loop {
        let v, more = resume(a);
        if !more { break; }
        yield v;
    }
}

coro fn pass_once<A>(var a: A) yield i64 {
    let v, more = resume(a);
    if more { yield v; }
}

coro fn top() yield i64 {
    pass(child_pos1 {});
    pass(child_pos2 {});
    pass(child_pos3 {});
    pass(child_ufcs {});
    pass_once(child_unmodified_loop {});
    pass_once(child_unmodified_ufcs {});
    pass(child_temp_and_local_ref { 99 });
    pass(child_live_after_expr {});
    pass(child_outer_loop_local {});
}

fn main() {
    var t = top {};
    loop {
        let v, more = resume(t);
        guard more else { break; }
        print(v);
    }
    var s = child_shrink_before_borrow {};
    let sv, sm = resume(s);
    print(sv, " ", sm);
    var u = child_ufcs_shrink_before_borrow {};
    let uv, um = resume(u);
    print(uv, " ", um);
}
