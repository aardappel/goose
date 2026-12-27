// The functions of the standard library that an abortfree function (§7.19) can
// call: a check added to one of them is an error here.
import std;
import math;
import vec;
import path;
import binary;
import time;

let lens = [3, 0, 7];

abortfree fn numbers(xs: const i64[:]) -> i64 {
    let big = count(xs) { it > 4 };
    let at = position(xs, 7);
    let i = find_index(xs) { it > 100 };
    var t = sum(xs) + fold(xs, 1) { a, b => a * 3 + b };
    let low = any(xs) { it < 0 };
    let high = all(xs) { it > 0 };
    if contains(xs, 5) && !low && high { t += big; }
    return t * 100 + at * 10 + (if i >= 0 { xs[i] } else { 1 });
}
abortfree fn made(xs: const i64[:]) -> i64[>..] {
    var out: i64[>..] = [];
    let odd = filter(xs) { it % 2 == 1 };
    out.append(odd);
    for x in xs { out.push(x * x); }
    return out;
}
abortfree fn text(s: const u8[:]) -> i64 {
    let t = trim(s);
    let n, ok = parse_int(t);
    if ok { return n; }
    if t.len > 2 && starts_with(t, "0x") {
        let h, hok = parse_uint(t[2..], 16);
        return if hok { h as! i64 } else { -1 };
    }
    if ends_with(t, "%") { return t.len; }
    let head, rest, more = split_once(t, ',');
    if more { return head.len * 10 + rest.len; }
    return -2 - find(t, "b");
}
abortfree fn joined(out: u8[>..]&, a: const u8[:], n: i64) {
    let parts = [a, "x", a];
    join(out, parts, ", ");
    let ws = words(a);
    for w in ws { out.append("|"); out.append(w); }
    push_utf8(out, 0xe9);
    to_lower(out[..]);
    format(out, n);
    path::join(out, a, "leaf");
}
abortfree fn packed(out: u8[>..]&, n: i64) {
    binary::write_u16le(out, n as! u16);
    binary::write_uleb128(out, n as! u64);
}
abortfree fn scalar(n: i64, x: f64) -> i64 {
    var state = rng { 1 };
    let r = rand_range(state, 5, 9);
    let y, m, d = time::civil_from_days(n);
    let v = normalize(float3 { x as! f32, 2.0, 2.0 });
    return min(max(n, r), clamp(n, 0, 90)) + ilog2(16) + y * 400 + m * 31 + d + round(length(v)) as! i64;
}

fn main() {
    let xs = [5, 2, 7, 9];
    print(numbers(xs[..lens[0]]), " ", numbers(xs[..lens[1]]), " ", made(xs));
    let texts = ["  42 ", "0xff", "50 %", "ab,cde", "cab", ""];
    for s in texts { print(text(s)); }
    var out: u8[>..] = [];
    joined(out, "One TWO", lens[2]);
    print(out);
    out.clear();
    packed(out, lens[2] * 100);
    for b in out { print(b as i64); }
    print(out.len, " ", scalar(lens[2], 1.0));
}
