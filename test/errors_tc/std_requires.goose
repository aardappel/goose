// error: this call can only fail: rand_range requires `size > 0` (here `lo - 5 > 0`), which is never so at this point
// error: this call can only fail: rand_int requires `n > 0` (here `0 > 0`), which is never so at this point
// error: this call can only fail: each_chunk requires `n > 0` (here `-1 > 0`), which is never so at this point
// error: this call can only fail: min requires `xs.len > 0` (here `none.len > 0`), which is never so at this point
// error: this call can only fail: last requires `xs.len > 0` (here `none.len > 0`), which is never so at this point
// error: this call can only fail: copy_from requires `dst.len == src.len` (here `to.len == xs.len`), which is never so at this point
// error: this call can only fail: csv::each_record requires `sep != '"'` (here `'"' != '"'`), which is never so at this point
// What the standard library's functions require of a call (§7.17).
import std;
import csv;

fn below(r: rng&, lo: i64) -> i64 {
    if lo < 0 || lo > 5 { return lo; }
    return r.rand_range(lo, lo - 5);
}
fn main() {
    var r = rng { 1 };
    print(r.rand_int(0));
    print(r.below(3));
    let xs = [1, 2, 3];
    each_chunk(xs, -1) { c, i => print(c); };
    var none: i64[>..<] = [];
    print(min(none));
    print(last(none));
    var to = [0, 0];
    copy_from(to, xs);
    csv::each_record("a,b", '"') { fields => print(fields.len); };
}
