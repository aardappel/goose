// stdlib/dictionary: keys that share a hash bucket.
//
// std's hash is a fixed function with no seed, so a program that chooses its
// keys can make many of them land in the same home bucket. The dictionary
// probes linearly, so inserts of such keys cost O(n^2) overall while the
// lookups stay correct. This test checks the correctness half at a size that
// is quick; the timing half is in the issue and is not a test.
//
// The keys are built by scanning for hashes with a given low 16 bits, which
// needs no inverse and no knowledge of the table.

import dictionary;
import os;

struct seeded_key { k: i64, seed: u64 }
fn hash(k: seeded_key) -> u64 { hash_seeded(k.seed, k.k as u64) }
fn eq(a: seeded_key, b: seeded_key) -> bool { a.k == b.k }

fn main() {
    let want = 0x1234 as u64;
    var keys: i64[>..] = [];
    var r = rng { s: 99 };
    while keys.len < 2000 {
        let x = rand_u64(r) as i64;
        if hash(x) & 65535 == want { keys.push(x); }
    }

    var d = dictionary<i64, i64> {};
    for i in keys.len { d.insert(keys[i], i); }
    if d.count != keys.len { print("count was ", d.count); exit(1); }
    for i in keys.len {
        var ok = false;
        block { let v = d.get(keys[i]); if v { ok = v == i; } }
        if !ok { print("lookup mismatch at ", i); exit(1); }
    }
    print("ok, ", d.count, " colliding keys, slots=", d.slots.len);

    // The same keys under a seeded hash. hash_seeded mixes a per-table seed
    // into the hash, so the low bits no longer line up and inserts stay
    // linear. The struct pairs the key with its seed so a dictionary can use
    // it as the key type.
    var seeded = dictionary<seeded_key, i64> {};
    for i in keys.len { seeded.insert(seeded_key { k: keys[i], seed: 12345 }, i); }
    var ok2 = seeded.count == keys.len;
    for i in keys.len {
        block { let v = seeded.get(seeded_key { k: keys[i], seed: 12345 }); if v { if v != i { ok2 = false; } } }
    }
    print("seeded ok: ", ok2, " slots=", seeded.slots.len);

    // The timing is a separate demo, not part of this test: it is
    // machine-dependent, and a suite test must have a fixed expected output.
    // Run `demo/hash_seeded_timing.goose` to see the same keys under the
    // default and a seeded hash.
}
