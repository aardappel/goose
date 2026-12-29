// all-levels
// Loops whose condition compares `1 << i`, inside another loop: MSVC 19.51
// silently ends them before they start unless the shift goes through
// GS_MSVC_BUG_SHL (runtime.h), C compiler bug [msvc-shifted-one-guard] of
// test/cc_bugs. The loop then sees what the one before it left in the register
// of the shifted value, so the numbers come from high to low.

import std;

enum Kind { A { v: i64 }, B { v: i64 } }

fn weight(k: Kind) -> i64 {
    match k {
        A a => { return a.v; },
        B b => { return b.v * 2; },
    }
}

fn pick(k: i64) -> i64 {
    if k == 0 { return 3; } else if k == 1 { return 4; } else { return 5; }
}

fn one() -> i64 { return 1; }

fn below(a: i64, b: i64) -> bool { return a < b; }

fn after_match(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        var lg = 0;
        while (1 << lg) < n { lg += 1; }
        print(lg, " ", w);
    }
}

fn after_returns(ns: i64[:]) {
    for n, k in ns {
        let w = pick(k);
        var lg = 0;
        while (1 << lg) < n { lg += 1; }
        print(lg, " ", w);
    }
}

fn from_calls(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        var lg = 0;
        while below(one() << lg, n) { lg += 1; }
        print(lg, " ", w);
    }
}

fn in_a_block(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        var lg = 0;
        loop {
            let bit = 1 << lg;
            let more = bit < n;
            if !more { break; }
            lg += 1;
        }
        print(lg, " ", w);
    }
}

// Needs no `match`: the count is known to fit the width.
fn downwards(ns: i64[:]) {
    for n in ns {
        var lg = 40;
        while (1 << lg) > n { lg -= 1; }
        print(lg);
    }
}

fn narrow(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        let n32 = n as i32;
        let u32s = n as u32;
        let n16 = n as i16;
        let u8s = (n & 63) as u8;
        var a = 0;
        while ((1 as i32) << a) < n32 { a += 1; }
        var b = 0;
        while ((1 as u32) << b) < u32s { b += 1; }
        var c = 0;
        while ((1 as i16) << c) < n16 { c += 1; }
        var d = 0;
        while ((1 as u8) << d) < u8s { d += 1; }
        print(a, " ", b, " ", c, " ", d, " ", w);
    }
}

fn unsigned64(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        let u = n as u64;
        var lg = 0;
        while ((1 as u64) << lg) < u { lg += 1; }
        print(lg, " ", w);
    }
}

fn assigned(ns: i64[:], ks: Kind[:]) {
    for n, k in ns {
        let w = weight(ks[k]);
        var lg = 0;
        loop {
            var bit = 1;
            bit <<= lg;
            let more = bit < n;
            if !more { break; }
            lg += 1;
        }
        print(lg, " ", w);
    }
}

fn main() {
    let ns = [16000, 1000, 50, 9];
    let ks: Kind[4] = [Kind.A { v: 1 }, Kind.B { v: 2 }, Kind.A { v: 3 }, Kind.B { v: 4 }];
    after_match(ns[..], ks[..]);
    after_returns(ns[..]);
    from_calls(ns[..], ks[..]);
    in_a_block(ns[..], ks[..]);
    downwards(ns[..]);
    narrow(ns[..], ks[..]);
    unsigned64(ns[..], ks[..]);
    assigned(ns[..], ks[..]);
}
