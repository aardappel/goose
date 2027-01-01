// A dictionary's home slot is the low bits of a key's hash, so keys that
// differ in any one run of their bits, the top ones too, must differ there.
import std;

// Whether 4096 keys take few of 4096 home slots, where keys with random
// hashes would take 2589 on average.
fn crowded<K>(keys: K[:]) -> bool {
    var used: bool[4096] = [false; 4096];
    var homes = 0;
    for k in keys {
        let home = hash(k) & 4095;
        if !used[home] { used[home] = true; homes++; }
    }
    return homes < 1800;
}

fn main() {
    var ints:   i64[>..] = [];
    var floats: f64[>..] = [];
    for i in 4096 { ints.push(i); floats.push(i * 0.5); }
    for shift in 53 {
        let shifted = map(ints) { i => i << shift };
        if crowded(shifted) { print("keys i << ", shift, " crowd"); }
    }
    print(crowded(ints), " ", crowded(floats));
}
