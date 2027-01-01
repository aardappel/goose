// An exit taken inside an element being pushed, or a run being appended,
// leaves the array as it was before (§4.3): out of a loop, out of the
// function with the array itself or another value as its result, and past
// calls. The array is a local, a parameter, or built where the result goes.
struct Node { v: i32, kids: i32[] }
struct Big { a: i64, b: i64, kids: i32[] }
fn g(d: i32) -> i32[>..] { var out: i32[>..] = [d]; return out; }
fn local() {
    var out: Node[>..] = [];
    for i in 0..5 {
        out.push(Node { v: i as i32, kids: { if i == 1 { continue; } if i == 3 { break; } g(9) } });
    }
    print("local ", out);
}
fn byref(out: Node[>..]&) {
    for i in 0..5 {
        out.push(Node { v: i as i32, kids: { if i == 1 { continue; } if i == 3 { break; } g(9) } });
    }
}
fn withloop() -> Node[>..] {
    var out: Node[>..] = [];
    for i in 0..4 {
        out.push(Node { v: i as i32, kids: {
            var k: i32 = 0;
            loop { k++; if k == 3 { break; } if i == 2 { return out; } }
            [k]
        } });
    }
    return out;
}
fn append2(out: i32[>..]&) {
    for i in 0..5 { out.append([1, 2, { if i == 1 { continue; } i as i32 }]); }
}
// The reference and the return destination share a stack. Only completed
// elements contribute to its size, including the size in a packed prefix.
struct Run { xs: Node[varint], after: i32 }
fn byalias(d: i64) -> Node[>..] {
    var out: Node[>..] = [Node { v: 4, kids: [] }];
    var dest .= out;
    dest.push(Node { v: 9, kids: {
        if d == 0 { return out; }
        if d == 1 { return [Node { v: 5, kids: [6] }]; }
        []
    } });
    return out;
}
fn packed(d: i64) -> Node[varint] {
    var out: Node[>..] = [Node { v: 7, kids: [] }];
    var dest .= out;
    dest.append([Node { v: 8, kids: [] }, Node { v: 9, kids: {
        if d == 0 { return out; }
        []
    } }]);
    return out;
}
// The value of a call in an earlier field ends no exit: the element left in a
// later one is still dropped.
struct Rec { name: u8[], kids: i32[], after: i32 }
fn tag(i: i64) -> u8[] { if i == 1 { return "one"; } "other" }
fn add(out: Rec[>..]&, i: i64) {
    out.push(Rec { name: tag(i), kids: { if i % 2 == 1 { return; } [7, 8] }, after: 5 });
}
fn named(i: i64) -> Rec[] {
    var out: Rec[>..] = [];
    var dest .= out;
    dest.push(Rec { name: tag(i), kids: { if i == 1 { return out; } [9] }, after: 4 });
    return out;
}
struct Recs { v: i64, recs: Rec[varint], after: i32 }
fn main() {
    local();
    var o: Node[>..] = [];
    byref(o);
    print("byref ", o);
    print("loop ", withloop());
    var a: i32[>..] = [];
    append2(a);
    print("append ", a);
    for i in 3 {
        var xs: Node[>..] = [];
        xs.append(byalias(i));
        xs.push(Node { v: 0, kids: [] });
        let r = Run { xs: packed(i), after: 11 };
        print(xs, " ", r.after, " ", r.xs.len);
    }
    tail2();
    var recs: Rec[>..] = [];
    for i in 3 { add(recs, i); }
    for i in 3 { recs.push(Rec { name: tag(i), kids: { if i == 0 { continue; } [i as! i32] }, after: 6 }); }
    print(recs);
    for i in 2 { print(Recs { v: i, recs: named(i), after: 3 }); }
}
fn far(d: i32) -> i32[>..] {
    var out: i32[>..] = [];
    for i in 0..d { out.push(i); if i == 2 { return -7 from outer; } }
    return out;
}
fn outer(o: Node[>..]&, d: i32) -> i64 {
    o.push(Node { v: d, kids: far(d) });
    return 1;
}
fn text(o: u8[>..]&) {
    for i in 0..4 { format(o, "<", i, { if i == 2 { continue; } "x" }, ">"); }
}
fn value_exit(d: i64) -> Node[>..] {
    var out: Node[>..] = [];
    for i in 0..4 {
        out.push(Node { v: i as i32, kids: { if i == d { return [Node { v: 77, kids: [1, 2] }]; }[5] } });
    }
    return out;
}
fn nested(d: i64) -> Node[>..] {
    var out: Node[>..] = [];
    for i in 0..3 {
        out.push(Node { v: 1, kids: {
            var t: i32[>..] = [];
            for j in 0..4 { t.append([j as i32, { if j == d { continue; } if i == d { return out; } 3 }]); }
            t[..]
        } });
    }
    return out;
}
fn tail2() {
    var o: Node[>..] = [];
    print(outer(o, 2), outer(o, 5), outer(o, 1)); print(o);
    var t: u8[>..] = []; text(t); print(t[..]);
    for i in 0..5 { print(value_exit(i)); print(nested(i)); }
}
