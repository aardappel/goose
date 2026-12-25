// spmd_fuzz seed=285 abort=none form=valfor
import std;

fn kernel(a1: i16[:], a2: u8[:], a3: u16[:], a4: u32[:], o5: distinct i8[:], o6: distinct u16[:], un7: i32, un8: i32, un9: u8) {
    let k_i8: i8 = 2;
    let k_i64: i64 = 15;
    let k_u8: u8 = un9;
    let k_u32: u32 = 12;
    let k_u64: u64 = 14;
    let k_f64: f64 = 100.0;
    simd for x, i in a4 {
        if !(o6[i] <= 4) {
        } else if (k_u8 <= (i)) || (k_i64 < i) {
            for j15 in 3..(7) {
                if (a2[(max(a4[i], (i as! u32)) % a2.len)] != 8) && (k_i8 > o5[i]) {
                } else if (k_u8 >= a4[((k_u64 as i64) % a4.len)]) || (k_f64 == 1.0e10) {
                    break;
                }
                if (i) >= 5 {
                    o5[i] = (((i)) as i8);
                } else if (k_u32 < a4[i]) && (un7 > (-2)) {
                    o5[i] *= k_i8;
                }
            }
        }
    }
}

fn fill_i8(xs: i8[:], seed: u64) {
    let edge: i8[8] = [(-128), (-127), (-2), (-1), 0, 1, 126, 127];
    var s: u64 = seed * 2654435761 + 1;
    for &x in xs {
        let r = s >> 20;
            x = edge[((r) % 8) as! i64];
    }
}

fn fill_u32(xs: u32[:], seed: u64) {
    var s: u64 = seed * 2654435761 + 1;
    for &x in xs {
        let r = s >> 20;
        if r % 9 == 0 {
        } else if r % 7 == 1 {
            x = s as! u32;
        } else {
        }
    }
}

fn hash_i8(xs: i8[:], canon: bool) -> u64 {
    var h: u64 = 14695981039346656037;
    for v in xs {
        h = (h ^ (v as! u64)) * 1099511628211;
    }
    return h;
}

fn main() {
    var lens: i64[>..] = [];
    lens.push(226);
    lens.push(7);
    for n in lens {
        var a1: i16[>..] = [];
        var a2: u8[>..] = [];
        a2.resize(n, 0);
        var a3: u16[>..] = [];
        var a4: u32[>..] = [];
        a4.resize(n, 0);
        fill_u32(a4, 733896088 + (n as! u64));
        var o5: i8[>..] = [];
        o5.resize(n, 0);
        fill_i8(o5, 862305994);
        var o6: u16[>..] = [];
        o6.resize(n, 0);
        kernel(a1, a2, a3, a4, o5, o6, (2) as! i32, 3, (4) as! u8);
        print(n, " o5 ", hash_i8(o5, false));
    }
}
