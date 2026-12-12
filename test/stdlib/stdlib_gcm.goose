// std's AES-GCM bulk (ghash_key, ghash_blocks and aes_gcm_blocks): the
// published test cases through a whole GCM built on them, and the functions
// against a reference built from the textbook GF(2^128) product (SP
// 800-38D's Algorithm 1) and the AES rounds, over every remainder of the
// six- and eight-block passes, both directions, the three key sizes,
// counters whose low byte or whole 32 bits wrap within a pass, and data
// split across calls. Nothing printed depends on the machine.

import std;

fn parse(s: const u8[:]) -> u8[>..] {
    var out: u8[>..] = [];
    var i = 0;
    while i + 1 < s.len {
        let hi = hex_digit(s[i]);
        let lo = hex_digit(s[i + 1]);
        out.push((hi * 16 + lo) as! u8);
        i += 2;
    }
    return out;
}

fn hex_digit(c: u8) -> i64 {
    if c >= '0' && c <= '9' { return c - '0'; }
    return (c - 'a') as i64 + 10;
}

fn hex(b: const u8[:]) -> u8[>..] {
    let digits = "0123456789abcdef";
    var out: u8[>..] = [];
    for x in b {
        out.push(digits[(x >> 4) as i64]);
        out.push(digits[(x & 15) as i64]);
    }
    return out;
}

fn to_block(b: const u8[:]) -> u64[2] {
    var lo: u64 = 0;
    var hi: u64 = 0;
    for i in 8 {
        lo |= (b[i] as u64) << (8 * i);
        hi |= (b[8 + i] as u64) << (8 * i);
    }
    return [lo, hi];
}

fn block_bytes(x: u64[2]) -> u8[16] {
    var b: u8[16] = [0; 16];
    for i in 16 { b[i] = ((x[i / 8] >> (8 * (i % 8))) & 0xff) as! u8; }
    return b;
}

fn be64(p: const u8[:]) -> u64 {
    var r: u64 = 0;
    for i in 8 { r = (r << 8) | p[i]; }
    return r;
}

fn put_be64(p: u8[:], x: u64) {
    for i in 8 { p[i] = ((x >> (56 - 8 * i)) & 0xff) as! u8; }
}

// The key schedule (FIPS 197 5.2), SubWord through aes_enc_last with a zero
// key, as stdlib_crypto does it.
fn expand(key: const u8[:]) -> u64[2][15] {
    let nk = key.len / 4;
    let rounds = nk + 6;
    var w: u32[60] = [0; 60];
    for i in nk {
        w[i] = key[4 * i] | (key[4 * i + 1] as u32) << 8 | (key[4 * i + 2] as u32) << 16 | (key[4 * i + 3] as u32) << 24;
    }
    var rcon: u32 = 1;
    for i in nk..4 * (rounds + 1) {
        var t = w[i - 1];
        if i % nk == 0 || (nk > 6 && i % nk == 4) {
            if i % nk == 0 { t = (t >> 8) | (t << 24); }
            let x: u64 = t | (t as u64) << 32;
            t = (aes_enc_last([x, x], [0, 0])[0] & 0xffffffff) as! u32;
            if i % nk == 0 {
                t ^= rcon;
                rcon = (rcon << 1) ^ (0x11b & (0 - (rcon >> 7)));
            }
        }
        w[i] = w[i - nk] ^ t;
    }
    var rk: u64[2][15] = [[0, 0]; 15];
    for r in rounds + 1 {
        rk[r] = [w[4 * r] | (w[4 * r + 1] as u64) << 32, w[4 * r + 2] | (w[4 * r + 3] as u64) << 32];
    }
    return rk;
}

fn encrypt(rk: const u64[2][15]&, rounds: i64, b: const u8[:]) -> u8[16] {
    var s = xor_block(to_block(b), rk[0]);
    for r in 1..rounds { s = aes_enc(s, rk[r]); }
    return block_bytes(aes_enc_last(s, rk[rounds]));
}

// AES-GCM with a 12-byte nonce: data encrypted (or decrypted) in place, and
// the tag over aad and the ciphertext.
fn gcm(key: const u8[:], nonce: const u8[:], aad: const u8[:], data: u8[:], decrypt: bool) -> u8[16] {
    let rounds = key.len / 4 + 6;
    let rk = expand(key);
    let zero: u8[16] = [0; 16];
    let hk = ghash_key(encrypt(rk, rounds, zero));
    var j0: u8[16] = [0; 16];
    for i in 12 { j0[i] = nonce[i]; }
    j0[15] = 1;
    var ctr = j0;
    ctr[15] = 2;
    var y: u8[16]  = [0; 16];
    var a: u8[>..] = [];
    a.append(aad);
    while a.len % 16 != 0 { a.push(0); }
    ghash_blocks(hk, y, a);
    let whole = data.len / 16 * 16;
    aes_gcm_blocks(rk[..rounds + 1], hk, ctr, y, data[..whole], decrypt);
    if whole < data.len {
        let ek = encrypt(rk, rounds, ctr);
        var last: u8[16] = [0; 16];
        let n = data.len - whole;
        if decrypt { for i in n { last[i] = data[whole + i]; } }
        for i in n { data[whole + i] ^= ek[i]; }
        if !decrypt { for i in n { last[i] = data[whole + i]; } }
        ghash_blocks(hk, y, last);
    }
    var lens: u8[16] = [0; 16];
    put_be64(lens[..8], (aad.len * 8) as u64);
    put_be64(lens[8..], (data.len * 8) as u64);
    ghash_blocks(hk, y, lens);
    let s = encrypt(rk, rounds, j0);
    var tag: u8[16] = [0; 16];
    for i in 16 { tag[i] = y[i] ^ s[i]; }
    return tag;
}

fn case(name: const u8[:], key: const u8[:], nonce: const u8[:], aad: const u8[:], pt: const u8[:]) {
    let k = parse(key);
    let n = parse(nonce);
    let a = parse(aad);
    var data = parse(pt);
    let tag = gcm(k, n, a, data, false);
    print(name, " ", hex(data), " ", hex(tag));
    let tag2 = gcm(k, n, a, data, true);
    print(name, " decrypts: ", data == parse(pt) && tag2 == tag);
}

// The published test cases (McGrew and Viega, "The Galois/Counter Mode of
// Operation", cases 2, 3, 4, 10 and 16).
fn published() {
    let k3 = "feffe9928665731c6d6a8f9467308308";
    let iv = "cafebabefacedbaddecaf888";
    let p3 = "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255";
    let p4 = "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39";
    let a4 = "feedfacedeadbeeffeedfacedeadbeefabaddad2";
    case("case 2", "00000000000000000000000000000000", "000000000000000000000000", "",
         "00000000000000000000000000000000");
    case("case 3", k3, iv, "", p3);
    case("case 4", k3, iv, a4, p4);
    case("case 10", "feffe9928665731c6d6a8f9467308308feffe9928665731c", iv, a4, p4);
    case("case 16", "feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", iv, a4, p4);
}

// x * y in GF(2^128), GCM's bit order, a bit at a time (SP 800-38D
// Algorithm 1): a value is the 128-bit integer of its block, high, low.
fn gf_mul(x1: u64, x0: u64, y1: u64, y0: u64) -> u64, u64 {
    var z1: u64 = 0;
    var z0: u64 = 0;
    var v1 = y1;
    var v0 = y0;
    for i in 128 {
        let bit = if i < 64 { (x1 >> (63 - i)) & 1 } else { (x0 >> (127 - i)) & 1 };
        if bit == 1 {
            z1 ^= v1;
            z0 ^= v0;
        }
        let lsb = v0 & 1;
        v0 = (v0 >> 1) | (v1 << 63);
        v1 = v1 >> 1;
        if lsb == 1 { v1 ^= 0xe100000000000000; }
    }
    return z1, z0;
}

// ghash_blocks of the reference.
fn ref_ghash(h: const u8[:], y: u8[16]&, blocks: const u8[:]) {
    var y1 = be64(y[..8]);
    var y0 = be64(y[8..]);
    let h1 = be64(h[..8]);
    let h0 = be64(h[8..]);
    var i = 0;
    while i < blocks.len {
        let r1, r0 = gf_mul(y1 ^ be64(blocks[i..i + 8]), y0 ^ be64(blocks[i + 8..i + 16]), h1, h0);
        y1 = r1;
        y0 = r0;
        i += 16;
    }
    put_be64(y[..8], y1);
    put_be64(y[8..], y0);
}

// aes_gcm_blocks of the reference: a block at a time, inc32 by hand.
fn ref_gcm_blocks(rk: const u64[2][15]&, rounds: i64, h: const u8[:], ctr: u8[16]&, y: u8[16]&, data: u8[:],
                  decrypt: bool) {
    var i = 0;
    while i < data.len {
        let ek = encrypt(rk, rounds, ctr);
        if decrypt { ref_ghash(h, y, data[i..i + 16]); }
        for j in 16 { data[i + j] ^= ek[j]; }
        if !decrypt { ref_ghash(h, y, data[i..i + 16]); }
        var c: u32 = (ctr[12] as u32) << 24 | (ctr[13] as u32) << 16 | (ctr[14] as u32) << 8 | ctr[15];
        c += 1;
        for j in 4 { ctr[12 + j] = ((c >> (24 - 8 * j)) & 0xff) as! u8; }
        i += 16;
    }
}

fn next(x: u64&) -> u64 {
    x += 0x9e3779b97f4a7c15;
    var z = x;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

fn fill(b: u8[:], seed: u64&) {
    for i in b.len { b[i] = (next(seed) & 0xff) as! u8; }
}

// The functions against the reference: n blocks of random data from a
// counter whose last bytes are given, each direction, one call or two.
fn against_reference() {
    var seed: u64 = 1;
    var cases = 0;
    var mismatches = 0;
    let lows: u32[5] = [0x00000002, 0x000000fd, 0x000000fa, 0x0000fff9, 0xfffffffd];
    for key_len in [16, 24, 32] {
        var key: u8[32] = [0; 32];
        fill(key[..key_len], seed);
        let rounds = key_len / 4 + 6;
        let rk = expand(key[..key_len]);
        let zero: u8[16] = [0; 16];
        let h = encrypt(rk, rounds, zero);
        let hk = ghash_key(h);
        for nb in 0..21 {
            for low in lows {
                for decrypt in [false, true] {
                    var data: u8[>..] = [];
                    data.resize(16 * nb, 0);
                    fill(data, seed);
                    var ctr0: u8[16] = [0; 16];
                    fill(ctr0[..12], seed);
                    for j in 4 { ctr0[12 + j] = ((low >> (24 - 8 * j)) & 0xff) as! u8; }
                    var y0: u8[16] = [0; 16];
                    fill(y0, seed);
                    var want = copy(data);
                    var wc = ctr0;
                    var wy = y0;
                    ref_gcm_blocks(rk, rounds, h, wc, wy, want, decrypt);
                    var got = copy(data);
                    var gc = ctr0;
                    var gy = y0;
                    aes_gcm_blocks(rk[..rounds + 1], hk, gc, gy, got, decrypt);
                    cases += 1;
                    if got != want || gc != wc || gy != wy { mismatches += 1; }
                    // The same in two calls, split at a random whole block.
                    let cut = if nb > 0 { 16 * ((next(seed) % (nb as u64 + 1)) as i64) } else { 0 };
                    var split = copy(data);
                    var sc = ctr0;
                    var sy = y0;
                    aes_gcm_blocks(rk[..rounds + 1], hk, sc, sy, split[..cut], decrypt);
                    aes_gcm_blocks(rk[..rounds + 1], hk, sc, sy, split[cut..], decrypt);
                    cases += 1;
                    if split != want || sc != wc || sy != wy { mismatches += 1; }
                }
            }
            // ghash_blocks over the same lengths.
            var blocks: u8[>..] = [];
            blocks.resize(16 * nb, 0);
            fill(blocks, seed);
            var y: u8[16] = [0; 16];
            fill(y, seed);
            var wy = y;
            ref_ghash(h, wy, blocks);
            ghash_blocks(hk, y, blocks);
            cases += 1;
            if y != wy { mismatches += 1; }
        }
    }
    print("against the reference: ", cases, " cases, ", mismatches, " mismatches");
}

// Encryption hashes what it writes and decryption what it reads: a round
// trip gives the plaintext back and the same hash.
fn round_trip() {
    var seed: u64 = 7;
    var ok = true;
    for nb in [1, 5, 6, 7, 8, 9, 13, 48, 61] {
        var key: u8[16] = [0; 16];
        fill(key, seed);
        let rk = expand(key);
        let zero: u8[16] = [0; 16];
        let hk = ghash_key(encrypt(rk, 10, zero));
        var data: u8[>..] = [];
        data.resize(16 * nb, 0);
        fill(data, seed);
        let plain = copy(data);
        var c0: u8[16] = [0; 16];
        fill(c0, seed);
        var ce = c0;
        var ye: u8[16] = [0; 16];
        aes_gcm_blocks(rk[..11], hk, ce, ye, data, false);
        var cd = c0;
        var yd: u8[16] = [0; 16];
        aes_gcm_blocks(rk[..11], hk, cd, yd, data, true);
        ok = ok && data == plain && ye == yd && ce == cd;
    }
    print("round trips: ", ok);
}

fn main() {
    published();
    against_reference();
    round_trip();
}
