// lsp: fixture for test/lsp_protocol.py: quick fixes for immutable `let`
// declarations (`let` -> `var`) and by-value `for`/`match` binders (`&x`),
// plus negative cases that must offer no quick fix.
struct Pt { x: i64, y: i64 }
struct Rec { let id: i64, n: i64 }
struct RecX { let x: i64 }
struct ConstBag { const y: i64[..4] }
struct RelNode { v: i64, next: RelNode&<u32>? }
struct Buf { n: i64 }
struct Task { id: i64, buf: linear Buf? }
enum VarEnum { A { x: i64 }, B }
enum RelEnum { Nil, Cons { v: i64, next: RelEnum..&<u32>? } }

let global_let = 1;

var task_bufs: Buf[>..] = [];
trusted fn task_take(n: i64) -> linear Buf& { return task_bufs.push(Buf { n: n }); }
trusted fn task_release(b: linear Buf&) {}
fn task_drop(b: linear Buf?) { if b { task_release(b); } }
fn pair() -> i64, i64 { return 1, 2; }

fn qf_let_assign() {
    let x = 1;
    x = 2;
    print(x);
}

fn qf_let_compound() {
    let x = 1;
    x += 2;
    print(x);
}

fn qf_let_inc() {
    let x = 1;
    x++;
    print(x);
}

fn qf_let_delayed(c: bool) {
    let x: i64;
    if c { x = 1; }
    x = 2;
    print(x);
}

fn qf_let_rebind() {
    var a = 1;
    var b = 2;
    let r = &a;
    r .= &b;
    print(r);
}

fn qf_let_rebind_delayed(c: bool) {
    var a = 1;
    var b = 2;
    let r: i64?;
    if c { r .= &a; }
    r .= &b;
    if r { print(r); }
}

fn qf_let_empty_arr() {
    let xs = [];
    print(xs.len);
}

fn qf_let_reusable() {
    reusable let pool: i64[>..] = [];
    print(pool.len);
}

fn qf_let_reusable_slices() {
    reusable[] /* let */ let pool: i64[>..] = [];
    print(pool.len);
}

fn qf_let_multi_decl() {
    let a, b = pair();
    b = 3;
    print(a + b);
}

fn qf_let_multi_assign() {
    var a = 0;
    let b = 0;
    a, b = pair();
    print(a + b);
}

fn qf_let_global() {
    global_let = 2;
}

fn qf_let_unicode() {
    let tag = "é🦆"; let x = 1;
    x = 2;
    print(tag, x);
}

fn qf_for_write() {
    var pts: Pt[>..] = [Pt { x: 1, y: 2 }];
    for p in pts {
        p.x += 1;
    }
}

fn qf_for_write_with_index() {
    var pts: Pt[>..] = [Pt { x: 1, y: 2 }];
    for p, i in pts {
        p.x = i;
    }
}

fn qf_for_inc() {
    var xs = [1, 2, 3];
    for x in xs {
        x++;
    }
}

fn qf_for_push() {
    var xs: i64[..4][>..] = [];
    for x in xs {
        x.push(1);
    }
}

fn qf_for_format() {
    var xs: u8[..8][>..] = [];
    for x in xs {
        format(x, 1);
    }
}

fn qf_for_relref() {
    var ns: RelNode[>..] = [];
    for n in ns { print(n.v); }
}

fn qf_for_linear() {
    var ts: Task[>..<] = [];
    ts.push(Task { id: 1, buf: task_take(1) });
    for t in ts { print(t.id); }
    while ts.len > 0 { var t = ts.pop(); task_drop(take(t.buf)); }
}

fn qf_match_write() {
    var es: VarEnum..[>..] = [];
    let e .= es.push(VarEnum.A { x: 1 });
    match e {
        A a => { a.x = 2; },
        B => {},
    }
}

fn qf_match_self_relref() {
    var ss: RelEnum..[>..] = [];
    let s0 .= ss.push(RelEnum.Nil);
    let s1 .= ss.push(RelEnum.Cons { v: 1, next: s0 });
    match s1 {
        Cons c => print(c.v),
        Nil => {},
    }
}

fn qf_match_nested_self_relref() {
    var ss: RelEnum..[>..] = [];
    let s0 .= ss.push(RelEnum.Nil);
    let s1 .= ss.push(RelEnum.Cons { v: 1, next: s0 });
    match s1 {
        Cons &c => match s1 {
            Cons c => print(c.v),
            Nil => {},
        },
        Nil => {},
    }
}

// Negative cases: none of these may offer a quick fix.
fn neg_const_assign() {
    const x = 1;
    x = 2;
    print(x);
}

fn neg_const_push() {
    const xs: i64[>..] = [];
    xs.push(1);
}

fn neg_let_const_push() {
    let xs: const i64[>..] = [];
    xs.push(1);
}

fn neg_let_field() {
    var r = Rec { id: 1, n: 2 };
    r.id = 3;
}

fn neg_let_field_index_shadow() {
    let x = 0;
    var arr = [RecX { x: 1 }];
    arr[x].x = 2;
}

fn neg_let_field_in_uninit_rhs() {
    let x: i64;
    var r = RecX { x: 1 };
    x = { r.x = 2; 3 };
    print(x);
}

fn neg_param_assign(x: i64) {
    x = 2;
    print(x);
}

fn neg_for_index_assign() {
    var pts: Pt[>..] = [Pt { x: 1, y: 2 }];
    for p, i in pts {
        i = 1;
        print(p.x);
    }
}

fn neg_for_range_assign() {
    for i in 0..3 {
        i = 1;
    }
}

fn neg_for_const_array() {
    const pts = [Pt { x: 1, y: 2 }];
    for p in pts {
        p.x += 1;
    }
}

fn neg_for_const_field_push() {
    var ss: ConstBag[>..] = [];
    for s in ss {
        s.y.push(1);
    }
}

fn neg_for_let_field_write() {
    var rs: Rec[>..] = [];
    for r in rs {
        r.id = 2;
    }
}

fn neg_match_fixed_mode() {
    var e: VarEnum = VarEnum.A { x: 1 };
    match e {
        A a => { a.x = 2; },
        B => {},
    }
}

// Nested field/index/slice paths and read-only specializations:
// When a copy binder's own underlying storage is writable, the checker's
// `Diagnostic::fix` offers `&x` as the message recommends (letting a follow-up
// diagnostic name any `const` or `let` field/element on the path); read-only
// specializations and non-writable iterables/scrutinees offer no quick fix.
struct Bag { xs: i64[..4] }
struct OuterConst { const inner: Pt }
struct OuterLetConst { let inner: const Pt }
struct OuterLet { let inner: Pt }
struct OuterRec { inner: Rec }
struct OuterMidLet { mid: OuterLet }
struct OuterRecArr { arr: Rec[2] }
struct OuterConstArr { const arr: Pt[2] }
struct OuterLetArr { let arr: Pt[2] }
struct OuterConstSlice { s: const Pt[:] }
struct OuterConstBag { const inner: Bag }
struct OuterLetBag { let inner: Bag }
enum NestedEnum { A { const cinner: Pt, rec: Rec, let linner: Pt }, B }

fn qf_for_nested_let_intermediate() {
    var ps: OuterLet[>..] = [OuterLet { inner: Pt { x: 1, y: 2 } }];
    for p in ps {
        p.inner.x = 2;
    }
}

fn qf_for_nested_let_array_elem() {
    var ps: OuterLetArr[>..] = [OuterLetArr { arr: [Pt { x: 1, y: 2 }, Pt { x: 3, y: 4 }] }];
    for p in ps {
        p.arr[0].x = 2;
    }
}

fn qf_for_nested_let_push() {
    var ps: OuterLetBag[>..] = [OuterLetBag { inner: Bag { xs: [] } }];
    for p in ps {
        p.inner.xs.push(1);
    }
}

fn qf_match_nested_let_intermediate() {
    var es: NestedEnum..[>..] = [];
    let e .= es.push(NestedEnum.A { cinner: Pt { x: 1, y: 2 }, rec: Rec { id: 1, n: 2 }, linner: Pt { x: 3, y: 4 } });
    match e {
        A a => { a.linner.x = 5; },
        B => {},
    }
}

fn neg_for_nested_const_field() {
    var ps: OuterConst[>..] = [OuterConst { inner: Pt { x: 1, y: 2 } }];
    for p in ps {
        p.inner.x = 2;
    }
}

fn neg_for_nested_let_const_field() {
    var ps: OuterLetConst[>..] = [OuterLetConst { inner: Pt { x: 1, y: 2 } }];
    for p in ps {
        p.inner.x = 2;
    }
}

fn neg_for_nested_let_leaf_field() {
    var ps: OuterRec[>..] = [OuterRec { inner: Rec { id: 1, n: 2 } }];
    for p in ps {
        p.inner.id = 2;
    }
}

fn neg_for_nested_let_whole_assign() {
    var ps: OuterMidLet[>..] = [OuterMidLet { mid: OuterLet { inner: Pt { x: 1, y: 2 } } }];
    for p in ps {
        p.mid.inner = Pt { x: 3, y: 4 };
    }
}

fn neg_for_array_let_leaf_field() {
    var ps: OuterRecArr[>..] = [OuterRecArr { arr: [Rec { id: 1, n: 2 }, Rec { id: 3, n: 4 }] }];
    for p in ps {
        p.arr[0].id = 2;
    }
}

fn neg_for_const_array_nested_field() {
    var ps: OuterConstArr[>..] = [OuterConstArr { arr: [Pt { x: 1, y: 2 }, Pt { x: 3, y: 4 }] }];
    for p in ps {
        p.arr[0].x = 2;
    }
}

fn neg_for_const_slice_nested_field() {
    var base = [Pt { x: 1, y: 2 }];
    var ps: OuterConstSlice[>..] = [OuterConstSlice { s: base[..] }];
    for p in ps {
        p.s[0].x = 2;
    }
}

fn neg_for_nested_const_field_push() {
    var ps: OuterConstBag[>..] = [OuterConstBag { inner: Bag { xs: [] } }];
    for p in ps {
        p.inner.xs.push(1);
    }
}

fn neg_match_nested_const_field() {
    var es: NestedEnum..[>..] = [];
    let e .= es.push(NestedEnum.A { cinner: Pt { x: 1, y: 2 }, rec: Rec { id: 1, n: 2 }, linner: Pt { x: 3, y: 4 } });
    match e {
        A a => { a.cinner.x = 5; },
        B => {},
    }
}

fn neg_match_nested_let_leaf_field() {
    var es: NestedEnum..[>..] = [];
    let e .= es.push(NestedEnum.A { cinner: Pt { x: 1, y: 2 }, rec: Rec { id: 1, n: 2 }, linner: Pt { x: 3, y: 4 } });
    match e {
        A a => { a.rec.id = 5; },
        B => {},
    }
}

fn call_readonly_slice() {
    const pts = [Pt { x: 1, y: 2 }];
    neg_for_readonly_slice_param(pts[..]);
}

fn neg_for_readonly_slice_param(pts: Pt[:]) {
    for p in pts {
        p.x = 2;
    }
}

fn call_readonly_match() {
    var es: VarEnum..[>..] = [];
    let e .= es.push(VarEnum.A { x: 1 });
    let ce: const VarEnum..& = e;
    neg_match_readonly_ref_param(ce);
}

fn neg_match_readonly_ref_param(e: VarEnum..&) {
    match e {
        A a => { a.x = 2; },
        B => {},
    }
}

fn qf_match_self_relref_multiline() {
    var ss: RelEnum..[>..] = [];
    let s0 .= ss.push(RelEnum.Nil);
    let s1 .= ss.push(RelEnum.Cons { v: 1, next: s0 });
    match s1 {
        Cons c =>
            print(c.v),
        Nil => {},
    }
}

// Rvalue/temporary iterables, nested copy binders, const-element containers,
// and call-returned references/slices:
type CPt = const Pt;
struct ConstElemBag { xs: (const Pt)[..4] }
struct OuterConstElemSlice { s: (const Pt)[:] }

fn make_pts() -> Pt[2] { return [Pt { x: 1, y: 2 }, Pt { x: 3, y: 4 }]; }
fn get_pts_slice(pts: Pt[:]) -> Pt[:] { return pts; }
fn get_var_enum(e: VarEnum..&) -> VarEnum..& { return e; }

fn neg_for_array_lit() {
    for p in [Pt { x: 1, y: 2 }] {
        p.x = 2;
    }
}

fn neg_for_call_rvalue() {
    for p in make_pts() {
        p.x = 2;
    }
}

fn neg_for_call_readonly_slice() {
    const pts = [Pt { x: 1, y: 2 }];
    for p in get_pts_slice(pts[..]) {
        p.x = 2;
    }
}

fn qf_for_call_writable_slice() {
    var pts = [Pt { x: 1, y: 2 }];
    for p in get_pts_slice(pts[..]) {
        p.x = 2;
    }
}

fn neg_for_nested_copy_binder() {
    var grid = [[Pt { x: 1, y: 2 }]];
    for row in grid {
        for p in row {
            p.x = 2;
        }
    }
}

fn qf_for_nested_ref_binder() {
    var grid = [[Pt { x: 1, y: 2 }]];
    for &row in grid {
        for p in row {
            p.x = 2;
        }
    }
}

fn neg_for_const_elem_array() {
    var xs: (const Pt)[>..] = [Pt { x: 1, y: 2 }];
    for p in xs {
        p.x = 2;
    }
}

fn neg_for_const_elem_alias() {
    var xs: CPt[>..] = [Pt { x: 1, y: 2 }];
    for p in xs {
        p.x = 2;
    }
}

fn call_const_elem_slice() {
    var xs: (const Pt)[>..] = [Pt { x: 1, y: 2 }];
    neg_for_const_elem_slice(xs[..]);
}

fn neg_for_const_elem_slice(xs: (const Pt)[:]) {
    for p in xs {
        p.x = 2;
    }
}

fn qf_for_const_elem_array_push() {
    var bs: ConstElemBag[>..] = [ConstElemBag { xs: [] }];
    for b in bs {
        b.xs.push(Pt { x: 1, y: 2 });
    }
}

fn neg_for_const_elem_slice_field() {
    var base: (const Pt)[>..] = [Pt { x: 1, y: 2 }];
    var ps: OuterConstElemSlice[>..] = [OuterConstElemSlice { s: base[..] }];
    for p in ps {
        p.s[0].x = 2;
    }
}

fn neg_match_call_readonly_ref() {
    var es: VarEnum..[>..] = [];
    let e .= es.push(VarEnum.A { x: 1 });
    let ce: const VarEnum..& = e;
    match get_var_enum(ce) {
        A a => { a.x = 2; },
        B => {},
    }
}

fn qf_match_call_writable_ref() {
    var es: VarEnum..[>..] = [];
    let e .= es.push(VarEnum.A { x: 1 });
    match get_var_enum(e) {
        A a => { a.x = 2; },
        B => {},
    }
}

fn qf_const_for_let() {
    let total = 0;
    const for <C> in [1, 2, 3] { total += C; }
    print(total);
}

fn qf_for_const_ref_array() {
    var a = Pt { x: 1, y: 2 };
    const rs: Pt&[1] = [a];
    for r in rs { r.x = 2; }
}

fn qf_for_to_bytes() {
    var p = [Pt { x: 1, y: 2 }];
    var xs: u8[..16][>..] = [];
    for x in xs { p.to_bytes(x); }
}

fn main() {}

// lsp: error 24
// lsp: error 30
// lsp: error 36
// lsp: error 43
// lsp: error 51
// lsp: error 60
// lsp: error 65
// lsp: error 70
// lsp: error 75
// lsp: error 81
// lsp: error 88
// lsp: error 93
// lsp: error 98
// lsp: error 105
// lsp: error 112
// lsp: error 119
// lsp: error 126
// lsp: error 133
// lsp: error 139
// lsp: error 145
// lsp: error 153
// lsp: error 163
// lsp: error 174
// lsp: error 184
// lsp: error 190
// lsp: error 195
// lsp: error 200
// lsp: error 206
// lsp: error 212
// lsp: error 217
// lsp: error 224
// lsp: error 231
// lsp: error 238
// lsp: error 245
// lsp: error 252
// lsp: error 259
// lsp: error 286
// lsp: error 293
// lsp: error 300
// lsp: error 308
// lsp: error 316
// lsp: error 323
// lsp: error 330
// lsp: error 337
// lsp: error 344
// lsp: error 351
// lsp: error 359
// lsp: error 366
// lsp: error 374
// lsp: error 383
// lsp: error 395
// lsp: error 408
// lsp: error 419
// lsp: error 436
// lsp: error 442
// lsp: error 449
// lsp: error 456
// lsp: error 464
// lsp: error 473
// lsp: error 481
// lsp: error 488
// lsp: error 499
// lsp: error 506
// lsp: error 514
// lsp: error 523
// lsp: error 532
// lsp: error 539
// lsp: error 546
// lsp: error 552
// lsp: action 24 "Change `let` to `var`" @23 -> "    var x = 1;"
// lsp: action 30 "Change `let` to `var`" @29 -> "    var x = 1;"
// lsp: action 36 "Change `let` to `var`" @35 -> "    var x = 1;"
// lsp: action 43 "Change `let` to `var`" @41 -> "    var x: i64;"
// lsp: action 51 "Change `let` to `var`" @50 -> "    var r = &a;"
// lsp: action 60 "Change `let` to `var`" @58 -> "    var r: i64?;"
// lsp: action 65 "Change `let` to `var`" @65 -> "    var xs = [];"
// lsp: action 70 "Change `let` to `var`" @70 -> "    reusable var pool: i64[>..] = [];"
// lsp: action 75 "Change `let` to `var`" @75 -> "    reusable[] /* let */ var pool: i64[>..] = [];"
// lsp: action 81 "Change `let` to `var`" @80 -> "    var a, b = pair();"
// lsp: action 88 "Change `let` to `var`" @87 -> "    var b = 0;"
// lsp: action 93 "Change `let` to `var`" @14 -> "var global_let = 1;"
// lsp: action 98 "Change `let` to `var`" @97 -> "    let tag = "é🦆"; var x = 1;"
// lsp: action 105 "Bind `p` by reference (`&p`)" @104 -> "    for &p in pts {"
// lsp: action 112 "Bind `p` by reference (`&p`)" @111 -> "    for &p, i in pts {"
// lsp: action 119 "Bind `x` by reference (`&x`)" @118 -> "    for &x in xs {"
// lsp: action 126 "Bind `x` by reference (`&x`)" @125 -> "    for &x in xs {"
// lsp: action 133 "Bind `x` by reference (`&x`)" @132 -> "    for &x in xs {"
// lsp: action 139 "Bind `n` by reference (`&n`)" @139 -> "    for &n in ns { print(n.v); }"
// lsp: action 145 "Bind `t` by reference (`&t`)" @145 -> "    for &t in ts { print(t.id); }"
// lsp: action 153 "Bind `a` by reference (`&a`)" @153 -> "        A &a => { a.x = 2; },"
// lsp: action 163 "Bind `c` by reference (`&c`)" @163 -> "        Cons &c => print(c.v),"
// lsp: action 174 "Bind `c` by reference (`&c`)" @174 -> "            Cons &c => print(c.v),"
// lsp: action 184 none
// lsp: action 190 none
// lsp: action 195 none
// lsp: action 200 none
// lsp: action 206 none
// lsp: action 212 none
// lsp: action 217 none
// lsp: action 224 none
// lsp: action 231 none
// lsp: action 238 none
// lsp: action 245 "Bind `s` by reference (`&s`)" @244 -> "    for &s in ss {"
// lsp: action 252 "Bind `r` by reference (`&r`)" @251 -> "    for &r in rs {"
// lsp: action 259 none
// lsp: action 286 "Bind `p` by reference (`&p`)" @285 -> "    for &p in ps {"
// lsp: action 293 "Bind `p` by reference (`&p`)" @292 -> "    for &p in ps {"
// lsp: action 300 "Bind `p` by reference (`&p`)" @299 -> "    for &p in ps {"
// lsp: action 308 "Bind `a` by reference (`&a`)" @308 -> "        A &a => { a.linner.x = 5; },"
// lsp: action 316 "Bind `p` by reference (`&p`)" @315 -> "    for &p in ps {"
// lsp: action 323 "Bind `p` by reference (`&p`)" @322 -> "    for &p in ps {"
// lsp: action 330 "Bind `p` by reference (`&p`)" @329 -> "    for &p in ps {"
// lsp: action 337 "Bind `p` by reference (`&p`)" @336 -> "    for &p in ps {"
// lsp: action 344 "Bind `p` by reference (`&p`)" @343 -> "    for &p in ps {"
// lsp: action 351 "Bind `p` by reference (`&p`)" @350 -> "    for &p in ps {"
// lsp: action 359 "Bind `p` by reference (`&p`)" @358 -> "    for &p in ps {"
// lsp: action 366 "Bind `p` by reference (`&p`)" @365 -> "    for &p in ps {"
// lsp: action 374 "Bind `a` by reference (`&a`)" @374 -> "        A &a => { a.cinner.x = 5; },"
// lsp: action 383 "Bind `a` by reference (`&a`)" @383 -> "        A &a => { a.rec.id = 5; },"
// lsp: action 395 none
// lsp: action 408 none
// lsp: action 419 "Bind `c` by reference (`&c`)" @418 -> "        Cons &c =>"
// lsp: action 436 none
// lsp: action 442 none
// lsp: action 449 none
// lsp: action 456 "Bind `p` by reference (`&p`)" @455 -> "    for &p in get_pts_slice(pts[..]) {"
// lsp: action 464 none
// lsp: action 473 "Bind `p` by reference (`&p`)" @472 -> "        for &p in row {"
// lsp: action 481 none
// lsp: action 488 none
// lsp: action 499 none
// lsp: action 506 "Bind `b` by reference (`&b`)" @505 -> "    for &b in bs {"
// lsp: action 514 "Bind `p` by reference (`&p`)" @513 -> "    for &p in ps {"
// lsp: action 523 none
// lsp: action 532 "Bind `a` by reference (`&a`)" @532 -> "        A &a => { a.x = 2; },"
// lsp: action 539 "Change `let` to `var`" @538 -> "    var total = 0;"
// lsp: action 546 "Bind `r` by reference (`&r`)" @546 -> "    for &r in rs { r.x = 2; }"
// lsp: action 552 "Bind `x` by reference (`&x`)" @552 -> "    for &x in xs { p.to_bytes(x); }"
