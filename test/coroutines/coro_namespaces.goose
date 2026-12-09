// runtime-debug, dump-runtime: coroutines declared in namespaces (§11.1), started, resumed and
// read by their qualified names and through a file's alias, called from
// coroutines of other namespaces, and held in fields, an array and a pool.
// Coroutines of one leaf name in two namespaces and the global one stay
// distinct, in the generated C too, where each frame's state is a struct
// named after its coroutine.
namespace a = alpha;

import slot_pool;
import ns.alpha;
import ns.beta;

// The leaf name both namespaces use.
coro fn count(n: i64) yield i64 {
    for i in n { yield 1000 + i; }
}

// A coroutine that writes its namespace itself.
coro fn beta::evens(n: i64) yield i64 {
    for i in n { yield 2 * i; }
}

fn sum<T>(g: T&) -> i64 {
    var s = 0;
    loop {
        let v, more = resume(g);
        guard more else { break; }
        s += v;
    }
    s
}

var frames: slot_pool<beta::stepper> = slot_pool<beta::stepper> { .. };

fn main() {
    var x = alpha::count { 4 };
    var y = beta::count { 4 };
    var z = count { 4 };
    print(sum(x), " ", result(x), " ", sum(y), " ", sum(z));
    var e = beta::evens { 4 };
    print(sum(e));

    // Through the alias, and a generic instance per argument type.
    var r = a::repeat<i64> { 7, 3 };
    var q = a::repeat { 2.5, 2 };
    print(sum(r));
    loop {
        let v, more = resume(q);
        guard more else { break; }
        print(v);
    }

    var m = alpha::mixed { 3 };
    print(sum(m), " ", m.result());

    var h = alpha::Holder { alpha::count { 3 }, 10 };
    print(alpha::drain(h));
    var both: alpha::count[2] = [alpha::count { 2 }, alpha::count { 3 }];
    print(sum(both[0]) + sum(both[1]), " ", result(both[1]));

    let k = frames.alloc_index(beta::stepper { 3 });
    let v0, m0 = resume(frames.items[k], beta::Step.Go);
    let v1, m1 = resume(frames.items[k], beta::Step.Go);
    let v2, m2 = resume(frames.items[k], beta::Step.Stop);
    print(v0, " ", v1, " ", m2, " ", result(frames.items[k]));
    frames.free(k);

    let cs = alpha::count_state { 5 };
    print(cs.n, " ", x.n);
}
