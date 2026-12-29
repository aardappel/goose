// What `goose check --claims` says of each function: expected/claims_report.txt
// holds the report on this program.

import std;

struct Item { weight: i32, tag: u8 }

var log: i32[>..] = [];

// Every check proven, so it could be declared checkfree.
fn total(items: const Item[:]) -> i64 {
    var sum = 0;
    for i in items.len { sum += items[i].weight; }
    sum
}

// The first is declared, the second is what a claim is for: one check stays,
// and with it an abort in every caller.
checkfree fn scale(to: distinct i32[:], from: const i32[:], by: i32) {
    if to.len != from.len { return; }
    for i in to.len { to[i] = from[i] * by; }
}
fn pick(items: const Item[:], at: i64) -> Item { items[at] }

// A call of a function that is one expression leaves nothing of the call.
fn share(sum: i64, n: i64) -> i64 { sum / n }
fn mean(items: const Item[:]) -> i64 { share(total(items), items.len) }

// Only grows what it is handed; the next may shorten it.
recursive fn gather(out: Item[>..]&, n: i64) {
    if n > 0 {
        out.push(Item { weight: n as i32, tag: 1 });
        gather(out, n - 1);
    }
}
recursive fn drain(out: Item[>..]&, n: i64) {
    if n > 0 && out.len > 0 {
        let last = out.pop();
        log.push(last.weight);
        drain(out, n - 1);
    }
}

// The block's checks are its writer's, and so are those of what it calls.
fn each<F>(n: i64) { for i in n { F(i); } }

// An id is checked where it is made, and not where it is used, unless the
// use reads the array's length before the call that adds the element.
type LogId = u32 in log;
recursive fn logged(weight: i32) -> LogId {
    if weight < 0 { return logged(-weight); }
    log.push(weight);
    return (log.len - 1) as LogId;
}
fn relog(weight: i32) -> i64 {
    let id = logged(weight);
    if log.len > 9 { return log[logged(weight)]; }
    let before = (id - 1) as LogId;
    return log[id] - log[before];
}

// A `requires` clause is a check of each call: the one that leaves it open
// lists it, and the function itself does not.
fn weight(items: const Item[:], at: i64) -> i64
    requires at >= 0 && at < items.len
{
    items[at].weight
}
fn both(items: const Item[:], n: i64) -> i64 {
    var sum = weight(items, n);
    for i in items.len { sum += weight(items, i); }
    sum
}
// Kept for its callers in C.
export fn claims_report_half(n: i64) -> i64 requires n > 0 { n / 2 }

coro fn count(n: i64) yield i64 { for i in n { yield i; } }

fn main() {
    var items: Item[>..] = [];
    gather(items, 6);
    print(total(items), " ", mean(items));
    var a: i32[..8] = [];
    var b: i32[..8] = [];
    for it in items { a.push(it.weight); b.push(0); }
    scale(b, a, 3);
    each(3) { print(pick(items, it * 2).weight, " ", b[it]); };
    drain(items, 2);
    print(items.len, " ", log.len, " ", relog(5));
    var c = count { 2 };
    let first, more = resume(c);
    print(first, " ", more);
    print(both(items, items[0].tag), " ", claims_report_half(8));
    assert(log.len == 3);
}
