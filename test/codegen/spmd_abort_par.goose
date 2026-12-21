// A bounds check in a `par simd for` lowered to lanes: the chunk whose lanes
// hold the index out of range stops the program with the message the plain
// loop gives, whichever thread runs it and however many lanes it has. A
// lane that is off may hold any index.

import std;

fn lookup(out: distinct i32[:], keys: const i32[:], table: const i32[:]) {
    assert(keys.len == out.len);
    par simd for i in out.len {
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
    for i in 1500 { keys.push(if i % 7 == 3 { 77 } else { i as! i32 % 19 }); }
    out.resize(1500, 0);
    lookup(out, keys, table);       // the lanes holding 77 would read table[155], and none does
    var s = 0;
    for v in out { s += v; }
    print(s);
    keys[1237] = 30;                // table[61]
    keys[1238] = 77;
    lookup(out, keys, table);
    print("not reached");
}
