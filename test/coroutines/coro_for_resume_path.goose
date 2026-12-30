// runtime-debug: a suspending `for` locates its sequence path on every
// iteration so variable-size field cursors and decoded relative-reference
// pointers never cross a coroutine yield.
struct Doc {
    title: u8[],
    nums:  i64[],
}

struct VarDoc {
    head: u8[varint],
    vals: i64[varint],
}

struct Box {
    label: u8[],
    nums:  i64[],
}

var boxes: Box[>..] = [];

struct Holder {
    box: Box&<u32 in boxes>,
}

struct SelfHolder {
    vals: i64[3],
    me:   SelfHolder&<u64>,
}

coro fn walk_doc(d: const Doc&) yield i64 {
    for x in d.nums {
        yield x;
    }
}

coro fn walk_vardoc(vd: const VarDoc&) yield i64 {
    for x, i in vd.vals {
        yield x + i;
    }
}

coro fn mutate_doc(d: Doc&) yield i64 {
    for &x, i in d.nums {
        yield x;
        x += i + 1;
        yield x;
    }
}

coro fn walk_rel(h: const Holder&) yield i64 {
    for x in h.box.nums {
        yield x;
    }
}

coro fn walk_self_rel(sh: const SelfHolder&) yield i64 {
    for x in sh.me.vals {
        yield x;
    }
}

coro fn walk_local_roots(d: const Doc&, h: const Holder&) yield i64 {
    let ld = d;
    for x in ld.nums {
        yield x;
    }
    let lb = h.box;
    for x in lb.nums {
        yield x;
    }
}

coro fn walk_nested(a: const Doc&, b: const Doc&) yield i64 {
    for x in a.nums {
        for y in b.nums {
            yield x * 10 + y;
        }
    }
}

fn drain(label: const u8[:], g) {
    var out: u8[>..] = [];
    out.append(label);
    loop {
        let v, more = resume(g);
        if !more { break; }
        out.append(" ");
        out.append(str(v));
    }
    print(out);
}

fn main() {
    let empty_doc = Doc { title: "empty", nums: [] };
    var w0 = walk_doc { empty_doc };
    drain("empty", w0);

    let single_doc = Doc { title: "one", nums: [42] };
    var w1 = walk_doc { single_doc };
    drain("single", w1);

    let doc = Doc { title: "hello world", nums: [10, 20, 30] };
    var w2 = walk_doc { doc };
    drain("doc", w2);

    let vdoc = VarDoc { head: "varint-prefix", vals: [100, 200, 300] };
    var wv = walk_vardoc { vdoc };
    drain("vardoc", wv);

    var mdoc = Doc { title: "mut", nums: [5, 10] };
    var wm = mutate_doc { mdoc };
    drain("mut", wm);
    print("mut_after ", mdoc.nums[0], " ", mdoc.nums[1]);

    let b0 = boxes.push(Box { label: "first", nums: [7, 8, 9] });
    let h = Holder { box: b0 };
    var wr = walk_rel { h };
    drain("rel", wr);

    let sh = SelfHolder { vals: [3, 6, 9], me: self };
    var ws = walk_self_rel { sh };
    drain("selfrel", ws);

    var wl = walk_local_roots { doc, h };
    drain("local", wl);

    let d1 = Doc { title: "a", nums: [1, 2] };
    let d2 = Doc { title: "bb", nums: [3, 4] };
    var wn = walk_nested { d1, d2 };
    drain("nested", wn);
}
