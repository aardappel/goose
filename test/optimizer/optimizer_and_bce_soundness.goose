fn min_u8(x: u8, y: u8) -> u8 {
    if x < y { return x; }
    return y;
}

fn bump_ref(p: i64&) {
    p += 1;
}

root struct PairRoot {
    a: i64[>..<],
    b: i64[>..<],
}

inline fn clear_on_ret(a: i64[>..<]&) {
    defer { a.clear(); }
    return;
}

recursive fn alias_step(n: i64, r: i64[..4]&) -> i64 {
    if n <= 0 {
        r.clear();
        return 0;
    }
    var loc: i64[..4] = [10, 20];
    if loc.len >= 1 {
        let _ = alias_step(n - 1, loc);
        if n == 999 {
            return loc[0]; // bce:keep
        }
    }
    return loc.len;
}

struct MutIdx { i: i64 }

fn format(out: u8[>..]&, m: MutIdx&) {
    m.i = 99;
    out.append("m");
}

fn check_bce_keeps(run_oob: bool, x: i32) -> i64 {
    var s = PairRoot { a: [7], b: [8] };
    if s.a.len >= 1 {
        let r .= s.a;
        r.clear();
        if run_oob {
            return s.a[0]; // bce:keep
        }
    }

    var arr: i64[>..<] = [11];
    if arr.len >= 1 {
        clear_on_ret(arr);
        if run_oob {
            return arr[0]; // bce:keep
        }
    }

    var table = [10, 20, 30];
    var m = MutIdx { i: 0 };
    if m.i >= 0 && m.i < table.len {
        let _ = str(m);
        if run_oob {
            return table[m.i]; // bce:keep
        }
    }

    if x >= 0 {
        let w = (x + 1) as i64;
        if w < table.len && run_oob {
            return table[w]; // bce:keep
        }
    }
    return m.i + s.a.len + arr.len;
}

fn main() {
    var x: u8 = 200;
    var big = 100;
    let bsum = ({ x }) + big;
    let msum = (match 0 { 0 => x, _ => big }) + big;
    print(bsum, " ", msum);

    var acc = 0;
    var a: u8 = 250;
    var b: u8 = 240;
    var c: u8 = 230;
    var base = 1000;
    for k in 0..3 {
        let cur = (200 + k) as u8;
        acc += min_u8(a, min_u8(b, min_u8(c, cur))) + base;
    }
    print(acc);

    var lanes = 0;
    for i in 0..5 {
        bump_ref(i);
        lanes = lanes * 10 + (i % 3);
    }
    print(lanes);

    var dummy: i64[..4] = [1];
    print(alias_step(1, dummy));
    print(check_bce_keeps(dummy.len == 999, dummy.len as i32));
}
