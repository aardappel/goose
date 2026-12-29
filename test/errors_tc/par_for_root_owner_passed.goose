// error: s may alias s.items, which the iterations of this par for write
// A root struct handed whole to a function is all of its fields (§11.3).
root struct State {
    items: i64[>..] = [],
    scratch: i64[>..] = [],
    count: i64 = 0
}

fn peek(s: const State&, k: i64) -> i64 { return s.items[k]; }

fn main() {
    var s = State { .. };
    for i in 4 { s.items.push(i + 1); }
    par for i in s.items.len { s.items[i] = peek(s, (i + 1) % 4) + 1; }
    print(s.items);
}
