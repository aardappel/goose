// What a call leaves of the facts about an array's length: a callee that only
// grows the arrays it is handed keeps an index below their lengths, one that
// shrinks or replaces them does not. An inlined body's writes land in the
// arguments it was given, not in whatever else is in reach.

import std;

root struct World { ents: i64[>..], log: i64[>..], n: i64 }

var journal: i64[>..] = [];

// Recursion keeps these calls calls.
recursive fn spawn(w: World&, depth: i64) {
    if depth > 0 { spawn(w, depth - 1); }
    w.ents.push(depth);
    w.log.push(w.ents.len);
}

recursive fn despawn(w: World&, depth: i64) {
    if depth > 0 { despawn(w, depth - 1); }
    if w.ents.len > 3 { w.ents.pop(); }
}

fn churn(w: World&, depth: i64) {
    spawn(w, depth);
    despawn(w, depth + 1);
}

recursive fn record(depth: i64) {
    if depth > 0 { record(depth - 1); }
    journal.push(depth);
}

recursive fn forget(depth: i64) {
    if depth > 0 { forget(depth - 1); }
    if journal.len > 2 { journal.pop(); }
}

fn after_growth(w: World&, i: i64) -> i64 {
    if i < 0 || i >= w.ents.len { return 0; }
    spawn(w, 1);
    return w.ents[i];   // bce:elide
}

fn after_shrink(w: World&, i: i64) -> i64 {
    if i < 0 || i >= w.ents.len { return 0; }
    despawn(w, 1);
    return w.ents[i];   // bce:keep
}

fn after_churn(w: World&, i: i64) -> i64 {
    if i < 0 || i >= w.ents.len { return 0; }
    churn(w, 1);
    return w.ents[i];   // bce:keep
}

// The longer array is no measure of what was as long as it before.
fn shadow(w: World&) -> i64 {
    var seen: i64[>..] = [];
    seen.resize(w.ents.len, 1);
    spawn(w, 0);
    var sum = 0;
    for i in w.ents.len - 1 { sum += seen[i]; }   // bce:keep
    return sum;
}

fn of_global(i: i64) -> i64 {
    if i < 0 || i >= journal.len { return 0; }
    record(1);
    let a = journal[i];   // bce:elide
    forget(1);
    return a + journal[i];   // bce:keep
}

fn note(w: World&, v: i64) { w.log.push(v); }
fn trim(w: World&) { if w.log.len > 1 { w.log.pop(); } }
fn stamp(w: World&) -> i64 { w.log.push(w.n); return w.log.len; }

// A push can redirect an array reference read through an old slot.
struct Holder { a: i64[..4]& }

recursive fn refill(s: Holder[..4]&, next: i64[..4]&) {
    s.push(Holder { a: next });
}

fn through_slot() -> i64 {
    var a: i64[..4] = [1, 2];
    var b: i64[..4] = [3];
    var s: Holder[..4] = [Holder { a }];
    let h = &s[0];
    s.clear();
    if h.a.len > 0 {
        refill(s, b);
        assert(h.a.len > 0);             // abort:keep
        s.pop();
        s.push(Holder { a });
        assert(h.a.len > 0);             // abort:keep
    }
    return h.a.len;
}

fn main() {
    var w = World { ents: [5, 6, 7, 8], log: [1, 2], n: 9 };
    let ks = [1, 3, 9];
    for k in ks {
        print(after_growth(w, k), " ", after_churn(w, k), " ", shadow(w));
        print(after_shrink(w, min(k, 1)));
    }
    for i in 4 { journal.push(i * 5); }
    print(of_global(1));

    var other: i64[>..] = [];
    for i in 20 { other.push(i); note(w, i); }
    let at = ks[1];
    if at >= 0 && at < other.len {
        trim(w);              // Writes w alone.
        print(other[at]);     // bce:elide
    }
    // The value pushed changes w, which leaves the count of pushes known.
    var stamps: i64[>..] = [];
    for i in 12 { stamps.push(stamp(w)); }
    print(stamps[11] - stamps[0]);   // bce:elide
    print(through_slot());
}
