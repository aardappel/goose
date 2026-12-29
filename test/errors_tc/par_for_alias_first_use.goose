// error: WEIGHTS may alias parameter out
// Of several conflicts in one loop the one reported is that of the captured
// variable used first, whatever order the checker's records of them lie in:
// here that of WEIGHTS, not of BIAS or GAIN. The imports are what make the
// records' addresses vary from run to run.
import std;
import os;
import binary;
import math;
import vec;

let WEIGHTS: f32[4] = [0.5, 0.25, 0.125, 0.125];
let BIAS: f32[4] = [1.0, 2.0, 3.0, 4.0];
let GAIN: f32[4] = [2.0, 2.0, 2.0, 2.0];
fn blend(out: distinct f32[:], xs: const f32[:]) {
    assert(out.len == xs.len);
    par for i in out.len {
        let w = WEIGHTS[(i + 1) & 3];
        let b = BIAS[(i + 2) & 3];
        out[i] = xs[i] * w * GAIN[(i + 3) & 3] + b;
    }
}
fn main() {
    var a: f32[>..] = [1.0, 2.0, 3.0, 4.0];
    var b: f32[>..] = [0.0, 0.0, 0.0, 0.0];
    blend(b, a);
    print(b[0]);
}
