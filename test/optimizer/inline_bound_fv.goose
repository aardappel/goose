// A body that still calls a specialization with bound function values is
// inlined via Call::fvremap, passing the copied variables through pointer
// parameters. A remaining callee that unwinds to the body still keeps the
// body a real frame, and global initializers do not inline bodies with
// remaining capturing calls.

root struct Big {
    a: i64[>..<] = [],
    b: i64[>..]  = [],
    c: i64[>..]  = [],
    d: i64[>..]  = [],
    x: i64       = 0,
}

var g_log_enabled: bool    = false;
var g_log_out:     u8[>..] = [];

fn cold_write_line<F>(tag: i64) {
    var buf: u8[..512] = [];
    var acc = tag;
    for _ in 2 {
        if acc % 2 == 0 { buf.append("a"); acc += 1; } else { buf.append("b"); acc += 2; }
        if acc % 3 == 0 { buf.append("c"); acc += 3; } else { buf.append("d"); acc += 4; }
        if acc % 5 == 0 { buf.append("e"); acc += 5; } else { buf.append("f"); acc += 6; }
        if acc % 7 == 0 { buf.append("g"); acc += 7; } else { buf.append("h"); acc += 8; }
        if acc % 11 == 0 { buf.append("i"); acc += 9; } else { buf.append("j"); acc += 10; }
        if acc % 13 == 0 { buf.append("k"); acc += 11; } else { buf.append("l"); acc += 12; }
    }
    F(buf);
    buf.push('\n');
    g_log_out.append(buf);
}

fn log_debug<F>(tag: i64) {
    guard !g_log_enabled else { cold_write_line(tag, F); return; }
}

inline fn helper_with_log(big: Big&, step: i64) -> i64 {
    big.x += step;
    log_debug(1) { out: u8[..512]& => format(out, ":", step, ":", big.x); };
    return big.x;
}

// Multi-return generic with bound function value: always stays out of line in
// Goose IR, forcing fvremap whenever its caller is inlined.
fn run_pair_fv<F>(count: i64) -> i64, i64 {
    var total = 0;
    for idx in count { total += F(idx); }
    return total, count;
}

// Called multiple times: each inlined copy passes its own locals, literal-bound
// parameter, and resizable.
inline fn multi_site_helper(seed: i64, step: i64) -> i64 {
    var acc = seed;
    var seen: i64[>..] = [];
    let sum, cnt = run_pair_fv(3) { idx: i64 =>
        acc += step + idx;
        seen.push(acc);
        acc
    };
    return sum + cnt + seen.len + acc;
}

// Two-level inlining: deep_inner into deep_mid into deep_outer, composing
// fvremap across both copies.
inline fn deep_inner(base: i64) -> i64 {
    var cur = base;
    let sum, _ = run_pair_fv(2) { idx: i64 =>
        cur += idx + base;
        cur
    };
    return sum + cur;
}

inline fn deep_mid(val: i64) -> i64 {
    var local = val * 2;
    let part = deep_inner(val);
    let extra, _ = run_pair_fv(2) { idx: i64 =>
        local += idx + part;
        local
    };
    return part + extra + local;
}

fn deep_outer(val: i64) -> i64 {
    return deep_mid(val) + deep_mid(val + 1);
}

// Named nested function passed as a bound function value to an out-of-line
// generic.
inline fn named_fv_host(mul: i64) -> i64 {
    var total = 0;
    fn add_scaled(idx: i64) -> i64 {
        total += idx * mul;
        return total;
    }
    let s1, _ = run_pair_fv(4, add_scaled);
    let s2, _ = run_pair_fv(3, add_scaled);
    return s1 + s2 + total;
}

// Defer inside an inlined body with a remaining bound-fv callee sees writes
// performed by the callee.
inline fn defer_with_fv(out: i64[>..]&, base: i64) -> i64 {
    var state = base;
    defer { out.push(state * 10); }
    let sum, _ = run_pair_fv(3) { idx: i64 =>
        state += idx + 1;
        state
    };
    return sum;
}

// A remaining callee that unwinds to unwind_target via plain return in its
// block keeps unwind_target a real frame in Goose IR.
inline fn unwind_target(limit: i64) -> i64 {
    var acc = 0;
    let _, _ = run_pair_fv(limit) { idx: i64 =>
        acc += idx + 1;
        if acc >= 6 { return acc * 100; }
        acc
    };
    return acc;
}

// A remaining callee unwinding past an intermediate inline fn (unwind_mid) to
// unwind_outer still allows unwind_mid to inline into unwind_outer, and its
// defer still runs on unwind.
fn unwind_outer(limit: i64, trace: i64[>..]&) -> i64 {
    inline fn unwind_mid(n: i64) -> i64 {
        var mark = n;
        defer { trace.push(mark); }
        let sum, _ = run_pair_fv(n) { idx: i64 =>
            mark += idx;
            if idx == 2 { return mark * 10 from unwind_outer; }
            mark
        };
        return sum;
    }
    return unwind_mid(limit) + 1;
}

// A global initializer cannot inline a body that still calls a capturing
// specialization (its locals have no owning specialization).
inline fn init_with_fv(seed: i64) -> i64 {
    var acc = seed;
    let sum, _ = run_pair_fv(2) { idx: i64 =>
        acc += idx + 1;
        acc
    };
    return sum + acc;
}

let g_init_fv: i64 = init_with_fv(3);

// BCE soundness: bound-fv callee mutating captured index kills bounds fact.
inline fn bce_fv_index(arr: i64[:], start: i64) -> i64 {
    var idx = start;
    if idx >= 0 && idx < arr.len {
        let _, _ = run_pair_fv(2) { step: i64 =>
            idx = arr.len - 1 - step + 1;
            idx
        };
        return arr[idx]; // bce:keep
    }
    return -1;
}

// BCE soundness: bound-fv callee shrinking a local array through a captured
// reference (the array itself is not captured) still kills the array length.
inline fn bce_fv_ref_shrink(do_read: bool) -> i64 {
    var items: i64[>..<] = [10, 20, 30];
    let ref_items = items;
    let len_before = items.len;
    let _, _ = run_pair_fv(1) { _: i64 =>
        ref_items.pop();
        0
    };
    if do_read { return items[len_before - 1]; } // bce:keep
    return items.len;
}

// BCE soundness: same provenance-root kill for a nested function.
inline fn bce_nested_ref_shrink(do_read: bool) -> i64 {
    var items: i64[>..<] = [10, 20, 30];
    let ref_items = items;
    fn pop_one() -> i64, i64 {
        ref_items.pop();
        return 0, 0;
    }
    let len_before = items.len;
    let _, _ = pop_one();
    if do_read { return items[len_before - 1]; } // bce:keep
    return items.len;
}

// BCE soundness: bound-fv callee shrinking a root struct component through a
// captured reference still kills the component length.
inline fn bce_root_ref_shrink(do_read: bool) -> i64 {
    var box = Big {};
    box.a.push(10);
    box.a.push(20);
    box.a.push(30);
    let ref_a = box.a;
    let len_before = box.a.len;
    let _, _ = run_pair_fv(1) { _: i64 =>
        ref_a.pop();
        0
    };
    if do_read { return box.a[len_before - 1]; } // bce:keep
    return box.a.len;
}

// BCE soundness: when a call with non-empty fvremap is itself inlined during
// re-folding inside a caller loop, copied provenance must remap through
// Inliner::outer so writes through a local alias still kill the outer array.
fn bce_refold_outer_prov(n: i64, do_read: bool) -> i64 {
    var items: i64[>..<] = [10, 20, 30];
    fn pop_via_alias(k: i64) {
        let alias = items;
        var acc = k;
        if acc % 2 == 0 { acc += 1; } else { acc += 2; }
        if acc % 3 == 0 { acc += 3; } else { acc += 4; }
        if acc % 5 == 0 { acc += 5; } else { acc += 6; }
        if acc != -999999 { alias.pop(); }
    }
    let len_before = items.len;
    if n > 0 { pop_via_alias(n); }
    if n > 1 { pop_via_alias(n + 1); }
    if do_read { return items[len_before - 1]; } // bce:keep
    return items.len;
}

// BCE soundness: a callback capturing a root struct (not its component
// directly) and aliasing a component inside the callback, then getting inlined
// during re-folding inside a caller loop, must remap the component VarDef too.
fn drive_cb<F>() { F(); }

inline fn bce_root_component_refold_fv(do_read: bool) -> i64 {
    var box = Big {};
    for idx in 8 { box.a.push(idx); }
    fn shrink() {
        let alias = box.a;
        if alias.len > 0 && alias.len < 50 { alias.pop(); }
    }
    let len_before = box.a.len;
    drive_cb(shrink);
    drive_cb(shrink);
    drive_cb(shrink);
    drive_cb(shrink);
    drive_cb(shrink);
    if do_read { return box.a[len_before - 1]; } // bce:keep
    return box.a.len;
}

inline fn bce_root_component_refold_nested(do_read: bool) -> i64 {
    var box = Big {};
    for idx in 8 { box.a.push(idx); }
    fn shrink() {
        let alias = box.a;
        if alias.len > 0 && alias.len < 50 { alias.pop(); }
    }
    let len_before = box.a.len;
    shrink();
    shrink();
    shrink();
    shrink();
    shrink();
    if do_read { return box.a[len_before - 1]; } // bce:keep
    return box.a.len;
}

// Checkfree caller invoking an inlined helper with a remaining bound-fv call.
inline fn cf_helper(val: i64) -> i64 {
    var acc = val;
    let sum, _ = run_pair_fv(3) { idx: i64 =>
        acc += idx;
        acc
    };
    return sum + acc;
}

checkfree fn checkfree_with_fv(val: i64) -> i64 {
    return cf_helper(val) + 1;
}

// simd for calling an inline fn whose body contains a remaining bound-fv call.
inline fn simd_step(val: i64) -> i64 {
    var acc = val;
    let sum, _ = run_pair_fv(2) { idx: i64 =>
        acc += idx + 1;
        acc
    };
    return sum + acc;
}

fn main() {
    var big = Big {};
    big.a.push(1);
    let r1 = helper_with_log(big, 3);
    g_log_enabled = true;
    let r2 = helper_with_log(big, 4);
    g_log_enabled = false;
    print(r1, " ", r2, " ", g_log_out.len > 0);
    print(g_log_out);

    print(multi_site_helper(1, 2), " ", multi_site_helper(10, 3), " ", multi_site_helper(0, 5));

    print(deep_outer(3));

    print(named_fv_host(4));

    var defer_trace: i64[>..] = [];
    let defer_sum = defer_with_fv(defer_trace, 2);
    print(defer_sum, " ", defer_trace);

    print(unwind_target(5), " ", unwind_target(2));

    var unwind_trace: i64[>..] = [];
    let u1 = unwind_outer(5, unwind_trace);
    let u2 = unwind_outer(2, unwind_trace);
    print(u1, " ", u2, " ", unwind_trace);

    print(g_init_fv);

    let arr = [3, 1, 4, 1, 5];
    print(bce_fv_index(arr, 0), " ", bce_fv_index(arr, 9));

    var dyn_flag: i64[>..] = [1];
    let never_read = dyn_flag.len == 999;
    print(bce_fv_ref_shrink(never_read), " ", bce_nested_ref_shrink(never_read), " ",
          bce_root_ref_shrink(never_read));

    var refold_acc = 0;
    for idx in 2 { refold_acc += bce_refold_outer_prov(idx + 2, never_read); }
    print(refold_acc);

    var comp_fv = 0;
    var comp_nested = 0;
    for _ in 1 {
        comp_fv = bce_root_component_refold_fv(never_read);
        comp_nested = bce_root_component_refold_nested(never_read);
    }
    print(comp_fv, " ", comp_nested);

    print(checkfree_with_fv(5));

    var lanes: i64[>..] = [0, 0, 0, 0];
    simd for &slot, idx in lanes { slot = simd_step(idx + 1); }
    print(lanes);
}
