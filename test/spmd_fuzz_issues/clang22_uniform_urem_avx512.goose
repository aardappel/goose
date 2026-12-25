// spmd_fuzz seed=80 abort=none form=valfor
import std;

fn kernel(a1: u16[:], a2: u16[:], a3: f32[:], a4: u32[:], o5: distinct i8[:], o6: distinct f32[:], un7: i64, un8: f64, un9: i8) {
    let k_i16: i16 = 12;
    simd for x, i in a1 {
        if (k_i16) == (-5) {
        } else if x >= (i) {
            continue;
        }
        o6[i] = (a3[(un7 % a3.len)]);
    }
}

fn main() {
    var lens: i64[>..] = [];
    lens.push(332);
    lens.push(16);
    for n in lens {
        var a1: u16[>..] = [];
        a1.resize(n, 0);
        var a2: u16[>..] = [];
        var a3: f32[>..] = [];
        a3.resize(n, 0);
        var a4: u32[>..] = [];
        var o5: i8[>..] = [];
        var o6: f32[>..] = [];
        o6.resize(n, 0);
        kernel(a1, a2, a3, a4, o5, o6, n * 1 - 1, n * 0.75 - 2.0, 0);
    }
}
