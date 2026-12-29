// A gather's bounds check in a lowered `simd for`: the lanes of the mask
// are checked together, and of several indices out of range the one
// reported is that of the lowest lane, the iteration the scalar loop would
// have stopped at. A lane that is off may hold any index.

import std;

fn lookup(out: distinct i32[:], keys: const i32[:], table: const i32[:]) {
    assert(keys.len == out.len);
    simd for i in out.len {
        var v: i32 = -1;
        let k = keys[i];
        if k != 77 { v = table[k * 2 + 1]; }
        out[i] = v;
    }
}

fn main() {
    var keys: i32[>..] = [];
    var table: i32[>..] = [];
    var out: i32[>..] = [];
    for i in 40 { table.push(i as! i32 * 5); }
    for i in 48 { keys.push(if i % 7 == 3 { 77 } else { i as! i32 % 19 }); }
    out.resize(48, 0);
    lookup(out, keys, table);       // the lanes holding 77 would read table[155], and none does
    var s = 0;
    for v in out { s += v; }
    print(s);
    keys[37] = 30;                  // table[61]
    keys[35] = 25;                  // table[51], two lanes earlier in the same vector
    keys[38] = 77;
    lookup(out, keys, table);
    print("not reached");
}
