// Demonstration, not a test: the same colliding keys under the default hash
// and under a seeded key type. Run with `goose run demo/hash_seeded_timing.goose`.
//
// Measured on this machine (Apple silicon, release build):
//   40000 colliding keys: default ms=598.7  seeded ms=3.9

import std;
import dictionary;
import os;

struct seeded_key { k: i64, seed: u64 }
fn hash(k: seeded_key) -> u64 { hash_seeded(k.seed, k.k as u64) }
fn eq(a: seeded_key, b: seeded_key) -> bool { a.k == b.k }

fn main() {
    let want = 0x1234 as u64;
    var keys: i64[>..] = [];
    var r = rng { s: 99 };
    while keys.len < 40000 {
        let x = rand_u64(r) as i64;
        if hash(x) & 65535 == want { keys.push(x); }
    }

    var def = dictionary<i64, i64> {};
    let t0 = clock();
    for i in keys.len { def.insert(keys[i], i); }
    let def_ms = (clock() - t0) * 1000.0;

    var keyed = dictionary<seeded_key, i64> {};
    let t1 = clock();
    for i in keys.len { keyed.insert(seeded_key { k: keys[i], seed: 12345 }, i); }
    let keyed_ms = (clock() - t1) * 1000.0;

    print("40000 colliding keys: default ms=", def_ms, " seeded ms=", keyed_ms);
}
