// runtime-debug all-levels
// Split root parameters pass only the fields a callee or its forward targets
// actually use (including aliases, recursion, const for, defer, and loop
// hoists) without allocating the full root descriptor on the native stack.
// A parameter whose live fields expand to more than maxsplitmembers (8) C
// arguments keeps the descriptor's address, as do callers forwarding to it.
// Multiple results keep helpers out of line across optimization levels.

root struct Big {
    a: i64[>..] = [], b: i64[>..] = [], c: i64[>..] = [], d: i64[>..] = [],
    e: i64[>..] = [], f: i64[>..] = [], g: i64[>..] = [], h: i64[>..] = [],
    x: i64 = 0,
}

struct Holder { big: Big& }

var side_effects: i64 = 0;

// Only touches `x` (1 live member <= 8): split to just `x`, no `Big_g` local.
fn touch_only_x(big: Big&, v: i64) -> i64, i64 {
    big.x += v;
    return big.x, v + 1;
}

// Touches `b` and forwards to `touch_only_x`: live fields are `{b, x}` (3 members).
fn forward_partial(big: Big&, v: i64) -> i64, i64 {
    big.b.push(v);
    let r, _ = touch_only_x(big, v);
    return r, big.b.len;
}

// Threshold boundary: 4 growable arrays = exactly 8 live members -> still split.
fn touch_eight(big: Big&, v: i64) -> i64, i64 {
    big.a.push(v); big.b.push(v); big.c.push(v); big.d.push(v);
    return big.a.len + big.c.len, big.b.len + big.d.len;
}

// Threshold boundary: 4 growable arrays + scalar `x` = 9 live members -> keeps `r_Big_g`.
fn touch_nine(big: Big&, v: i64) -> i64, i64 {
    big.a.push(v); big.b.push(v); big.c.push(v); big.d.push(v);
    big.x += v;
    return big.a.len + big.d.len, big.x;
}

// Forwards to `touch_nine`: forced to keep `r_Big_g`.
fn forward_to_nine(big: Big&, v: i64) -> i64, i64 {
    big.x += 1;
    let p, q = touch_nine(big, v);
    return p + big.x, q;
}

// Calls both a descriptor-pointer callee (`touch_nine`) and a pruned split callee
// (`touch_only_x`): this caller keeps `r_Big_g`, while `touch_only_x` stays split.
fn caller_of_both(big: Big&, v: i64) -> i64, i64 {
    let p, _ = touch_nine(big, v);
    let q, _ = touch_only_x(big, v);
    return p, q;
}

// Never touches any field of `big`: passes 0 C arguments for `big`.
fn unused_root(big: Big&, v: i64) -> i64, i64 {
    return v * 2, v + 3;
}

// Root-only parameter with 0 live fields: emits a `(void)` C signature.
recursive fn unused_only(big: Big&) -> i64 {
    if side_effects < 0 { return unused_only(big); }
    return side_effects;
}

// Aliases and forwards an unused root parameter: still 0 C arguments for `big`.
fn unused_alias_fwd(big: Big&, v: i64) -> i64, i64 {
    let t = big;
    return unused_root(t, v);
}

fn note_side_effect(big: Big&) -> Big& {
    side_effects += 1;
    return big;
}

// Mutual recursion: `rec_a` touches `c`, `rec_b` touches `d` -> both get `{c, d}`.
recursive fn rec_a(big: Big&, n: i64) -> i64 {
    big.c.push(n);
    if n > 0 { return rec_b(big, n - 1) + big.c.len; }
    return big.c.len;
}
recursive fn rec_b(big: Big&, n: i64) -> i64 {
    big.d.push(n);
    if n > 0 { return rec_a(big, n - 1) + big.d.len; }
    return big.d.len;
}

// Swapped parameters in recursion: both `p` and `q` get `{a, x}`.
recursive fn swap_rec(p: Big&, q: Big&, n: i64) -> i64 {
    p.a.push(n);
    q.x += n;
    if n > 0 { return swap_rec(q, p, n - 1) + p.a.len; }
    return q.x;
}

// Two root parameters of the same type with distinct live-field subsets:
// `p` gets `{a}`, `q` gets `{x}`.
fn pair_diff(p: Big&, q: Big&, v: i64) -> i64, i64 {
    p.a.push(v);
    q.x += v;
    return p.a.len, q.x;
}

// `const for` over `fields<Big>` is the sole access to `x` (no direct `big.x`).
fn const_for_x(big: Big&, v: i64) -> i64, i64 {
    const for <N, A> in fields<Big> {
        const if N == "x" { big.A += v; }
    }
    return v, v + 1;
}

// Two specializations with identical non-root C parameters (`gs_i64 v_g, ...`)
// that differ only in which field of `big` is live: MergeSpecs must keep them separate.
fn pick_field<F>(big: Big&, v: i64) -> i64, i64 {
    return F(big, v), v;
}

// Direct body touches `a`, trailing block (`fvbody`) touches `b`, `defer` touches `x`.
// Missing any one path would omit its field from the signature.
fn apply_big<F>(big: Big&) -> i64, i64 {
    defer { big.x += 5; }
    big.a.push(1);
    let r = F(big);
    return r, big.a.len;
}

// Loop over a growable field (exercises loop view hoisting).
fn sum_a(big: Big&) -> i64, i64 {
    var acc: i64 = 0;
    for i in big.a.len { acc += big.a[i]; }
    return acc, big.a.len;
}

fn main() {
    var b1 = Big { .. };
    var b2 = Big { .. };
    var hs: Holder[>..] = [];
    hs.push(Holder { b2 });

    let x1, x2 = touch_only_x(b1, 10);
    print(x1, " ", x2);

    let f1, f2 = forward_partial(b1, 7);
    print(f1, " ", f2);

    let e1, e2 = touch_eight(b1, 3);
    print(e1, " ", e2);

    let n1, n2 = touch_nine(b1, 4);
    print(n1, " ", n2);

    let fn1, fn2 = forward_to_nine(b1, 5);
    print(fn1, " ", fn2);

    let cb1, cb2 = caller_of_both(b2, 2);
    print(cb1, " ", cb2);

    let u1, u2 = unused_root(b1, 5);
    let u3, u4 = unused_alias_fwd(b1, 6);
    let u5, u6 = unused_root(note_side_effect(b2), 7);
    let uh1, uh2 = unused_root(hs[0].big, 8);
    let uo = unused_only(b1);
    print(u1, " ", u2, " ", u3, " ", u4, " ", u5, " ", u6, " ", uh1, " ", uh2, " ",
          uo, " ", side_effects);

    print(rec_a(b1, 3));
    print(swap_rec(b1, b1, 3));
    let pd1, pd2 = pair_diff(b1, b2, 13);
    print(pd1, " ", pd2);

    let cf1, cf2 = const_for_x(b1, 11);
    print(cf1, " ", cf2, " ", b1.x);

    let pk0a, pk0b = pick_field(b2, 9) { b, v => b.a.push(v); b.a.len };
    let pk1a, pk1b = pick_field(b2, 8) { b, v => b.b.push(v); b.b.len };
    print(pk0a, " ", pk0b, " ", pk1a, " ", pk1b);

    let ap1, ap2 = apply_big(b2) { b => b.b.push(3); b.b.len };
    print(ap1, " ", ap2, " ", b2.x);

    let sa1, sa2 = sum_a(b1);
    print(sa1, " ", sa2);
}
