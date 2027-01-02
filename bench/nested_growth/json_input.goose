// The text the json_* programs parse.

import std;
import json;
import rng;

let N = 40000;                            // records
let REPS = 15;

fn word(out: u8[>..]&, seed: u64) {
    var r = seed;
    out.push('"');
    for i in 3 + xs_mod(r, 9) { r = xs_next(r); out.push(('a' + xs_mod(r, 26)) as! u8); }
    out.push('"');
}

// An array of records, each with its members in an order of its own and now
// and then one left out.
fn generate(out: u8[>..]&) {
    var r: u64 = 88172645463325252;
    out.append("[");
    for i in N {
        r = xs_next(r);
        if i > 0 { out.append(",\n"); }
        out.push('{');
        var left = 127;
        var first = true;
        for step in 40 {
            r = xs_next(r);
            let f = xs_mod(r, 7);
            if (left >> f) & 1 == 0 || xs_mod(r >> 40, 9) == 0 { continue; }
            left &= ~(1 << f);
            if !first { out.push(','); }
            first = false;
            match f {
                0 => { format(out, "\"id\":", i); },
                1 => { out.append("\"name\":"); word(out, r); },
                2 => { format(out, "\"score\":", xs_mod(r, 1000), ".25"); },
                3 => { format(out, "\"active\":", xs_mod(r, 2) == 0); },
                4 => {
                    out.append("\"address\":{\"street\":"); word(out, r >> 7);
                    if xs_mod(r >> 30, 2) == 0 { out.append(",\"city\":"); word(out, r >> 13); }
                    format(out, ",\"zip\":", xs_mod(r, 100000), "}");
                },
                5 => {
                    out.append("\"tags\":[");
                    for t in xs_mod(r >> 5, 6) {
                        if t > 0 { out.push(','); }
                        word(out, r >> (t + 3) as! u64);
                    }
                    out.push(']');
                },
                _ => {
                    out.append("\"grid\":[");
                    for y in 3 {
                        if y > 0 { out.push(','); }
                        format(out, "[", xs_mod(r >> 3, 50), ",", y, ",", xs_mod(r >> 9, 70), "]");
                    }
                    out.push(']');
                },
            }
        }
        out.append("}");
    }
    out.append("]");
}

// The document.
var text: u8[>..] = [];
