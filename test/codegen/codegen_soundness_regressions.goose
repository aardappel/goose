fn make_two() -> i64[>..] {
    return [100, 200];
}

fn refill_after_early_exit(out: i64[>..]&, stop: bool) {
    out.push(7);
    if stop {
        return;
    }
    out = make_two();
}

struct Sub { v: i64 }

struct BigHolder {
    pad0: i64[10],
    sub: Sub,
}

fn read_after_alias_write(x: BigHolder, r: Sub&) -> i64 {
    r.v = 999;
    return x.sub.v;
}

fn read_arr_after_slice_write(x: i64[..16], s: i64[:]) -> i64 {
    s[0] = 888;
    return x[0];
}

fn bump(x: i64&) {
    x += 10;
}

var branch_defers = 0;

inline fn flag_with_defer(v: bool) -> bool {
    defer { branch_defers += 1; }
    return v;
}

struct SmallPair { a: i64, b: i64 }

fn diverge_in_expr(flag: bool) -> i64 {
    if flag {
        return SmallPair { a: 1, b: (return 42) }.a;
    }
    var sum = 0;
    for k in 0..3 {
        let p = SmallPair { a: k, b: if k == 1 { continue } else { 10 } };
        sum += p.a + p.b;
    }
    let lv = loop {
        let arr: i64[>..] = [1, (break 5)];
        sum += arr.len;
    };
    return sum + lv;
}

struct EscapeTag { x: i64 }
var escaped_val = 0;

fn outer_format_escape() -> i64 {
    fn helper(t: EscapeTag) -> u8[>..] {
        return str(t);
    }
    return helper(EscapeTag { x: 77 }).len;
}

fn format(out: u8[>..]&, t: EscapeTag) {
    if t.x == 77 {
        escaped_val = t.x;
    }
    out.format(t.x);
}

struct VarPadded {
    prefix: u8[],
    pad 8,
    tail: u32,
}

fn main() {
    var out: i64[>..] = [];
    refill_after_early_exit(out, false);
    print(out.len, " ", out[0], " ", out[1]);

    var bh = BigHolder { pad0: [0; 10], sub: Sub { v: 55 } };
    print(read_after_alias_write(bh, bh.sub), " ", bh.sub.v);

    var lim: i64[..16] = [33, 44];
    let sl = lim[..];
    print(read_arr_after_slice_write(lim, sl), " ", lim[0]);

    var iters = 0;
    var bumped_sum = 0;
    for idx, i in 0..4 {
        var idx_copy = idx;
        bump(i);
        bump(idx);
        iters += 1;
        bumped_sum += i + idx - idx_copy;
    }
    print(iters, " ", bumped_sum);

    if flag_with_defer(true) && !flag_with_defer(false) {
        print(branch_defers);
    }

    print(diverge_in_expr(true), " ", diverge_in_expr(false));
    print(outer_format_escape(), " ", escaped_val);

    var src_vp: VarPadded[>..] = [VarPadded { prefix: "hi", tail: 9 }];
    let full_img = src_vp.to_bytes();
    let parsed, ok = from_bytes<VarPadded[>..]>(full_img[..^6]);
    print(ok, " ", parsed.len);
}
