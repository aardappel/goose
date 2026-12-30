// stdlib/std.goose's byte sets over searches of 32 bytes and more, which on
// x86-64 with AVX2 test blocks of 32 bytes: every byte value in both halves
// of a block, members either side of each block's edges and of the
// overlapping last block, pairs whose second byte is up to two blocks on,
// and text of a few letters from every start, compared with plain loops.
// stdlib_byteset_blocks.goose does the same over 16-byte blocks.
import std;

fn plain_any(s: u8[:], m: bool[256]&) -> i64 {
    for c, i in s { if m[c] { return i; } }
    return -1;
}

fn plain_pair(s: u8[:], a: bool[256]&, d: i64, b: bool[256]&) -> i64 {
    var i = 0;
    while i + d < s.len {
        if a[s[i]] && b[s[i + d]] { return i; }
        i += 1;
    }
    return -1;
}

// How many of find_all's searches of s go wrong, against a plain loop: with
// room for every hit, for all but the last, for one, and for none, where the
// written prefix must match and the rest of out be left alone.
fn wrong_alls(s: u8[:], m: bool[256]&, set: ByteSet&) -> i64 {
    var want: i64[>..] = [];
    for c, i in s { if m[c] { want.push(i); } }
    var wrong = 0;
    for cap in [s.len, want.len, max(want.len - 1, 0), min(want.len, 1), 0] {
        var got = [-1; 400];
        let n = find_all(s, set, got[..cap]);
        let wn = min(want.len, cap);
        if n != wn || got[..wn] != want[..wn] || (wn < 400 && got[wn] != -1) { wrong += 1; }
    }
    return wrong;
}

fn of(bytes: u8[:]) -> bool[256] {
    var m: bool[256] = [false; 256];
    for b in bytes { m[b] = true; }
    return m;
}

fn not(m: bool[256]) -> bool[256] {
    var r = m;
    for &x in r { x = !x; }
    return r;
}

fn range(lo: i64, hi: i64) -> bool[256] {
    var m: bool[256] = [false; 256];
    for b in lo..hi + 1 { m[b] = true; }
    return m;
}

// The first byte not in m, or -1 for the set of every byte.
fn outside(m: bool[256]&) -> i64 {
    for x, b in m { if !x { return b; } }
    return -1;
}

fn inside(m: bool[256]&) -> i64 {
    for x, b in m { if x { return b; } }
    return -1;
}

fn main() {
    var sets: (bool[256])[>..] = [];
    sets.push(of("e"));
    sets.push(of([0x80]));
    sets.push(of("ab"));
    sets.push(of("abz"));
    sets.push(not(of(" ")));
    sets.push(not(of(" \"q")));
    sets.push(range('0', '9'));
    sets.push(range(0x70, 0x8f));
    sets.push(not(range('a', 'z')));
    sets.push(of("GPgp"));
    sets.push(of([0, 0x7f, 0x80, 0xff, 'x']));
    var evens: bool[256] = [false; 256];
    for b in 128 { evens[2 * b] = true; }
    sets.push(evens);
    var prepared: ByteSet[>..] = [];
    var kinds: u8[>..] = [];
    for &m in sets {
        let s = byte_set(m);
        format(kinds, " ", s.kind, if s.invert { "i" } else { "" });
        prepared.push(s);
    }
    print("kinds:", kinds);

    var searches = 0;
    var alls = 0;
    var found = 0;
    var wrong = 0;
    let ds = [1, 9, 31, 32, 33, 63];

    // Every byte at each position of a 64-byte search, then a member at
    // each position of longer ones, alone and as the first of a pair.
    for &m, k in sets {
        let fill = outside(m);
        let k2 = (k * 5 + 1) % sets.len;
        let member = inside(sets[k2]);
        var buf: u8[>..] = [];
        for i in 300 { buf.push(fill as! u8); }
        for pos in 64 {
            for b in 256 {
                buf[pos] = b as! u8;
                let s = buf[..64];
                let want = plain_any(s, m);
                if find_any(s, prepared[k]) != want {
                    wrong += 1;
                    print("any ", k, " 64 ", pos, " ", b);
                }
                let wa = wrong_alls(s, m, prepared[k]);
                if wa > 0 {
                    wrong += wa;
                    print("all ", k, " 64 ", pos, " ", b);
                }
                alls += 5;
                searches += 1;
                if want >= 0 { found += 1; }
            }
            buf[pos] = fill as! u8;
        }
        let first = inside(m);
        for n in [32, 33, 47, 63, 64, 65, 95, 96, 97, 128, 161, 200] {
            for st in [0, 5] {
                for pos in n {
                    buf[st + pos] = first as! u8;
                    let s = buf[st..st + n];
                    let want = plain_any(s, m);
                    if find_any(s, prepared[k]) != want {
                        wrong += 1;
                        print("any ", k, " ", n, " ", st, " ", pos);
                    }
                    let wa = wrong_alls(s, m, prepared[k]);
                    if wa > 0 {
                        wrong += wa;
                        print("all ", k, " ", n, " ", st, " ", pos);
                    }
                    alls += 5;
                    searches += 1;
                    if want >= 0 { found += 1; }
                    for d in ds {
                        if pos + d < n {
                            let keep = buf[st + pos + d];
                            buf[st + pos + d] = member as! u8;
                            let pw = plain_pair(s, m, d, sets[k2]);
                            if find_pair(s, prepared[k], d, prepared[k2]) != pw {
                                wrong += 1;
                                print("pair ", k, " ", k2, " ", d, " ", n, " ", st, " ", pos);
                            }
                            searches += 1;
                            if pw >= 0 { found += 1; }
                            buf[st + pos + d] = keep;
                        }
                    }
                    buf[st + pos] = fill as! u8;
                }
            }
        }
    }

    // Text of a few letters, searched from every start up to 40 and to
    // every end down to 40 bytes before it, for every pair of sets.
    var text: u8[>..] = [];
    var x: u32 = 12345;
    let letters = "aeqz0 \x80G";
    for i in 400 {
        x = x * 1103515245 + 12345;
        text.push(letters[((x >> 16) % 8) as! i64]);
    }
    for &ma, ka in sets {
        for &mb, kb in sets {
            for d in ds {
                for st in 40 {
                    for cut in [0, 7, 31, 40] {
                        let s = text[st..text.len - cut];
                        let pw = plain_pair(s, ma, d, mb);
                        if find_pair(s, prepared[ka], d, prepared[kb]) != pw {
                            wrong += 1;
                            print("text pair ", ka, " ", kb, " ", d, " ", st, " ", cut);
                        }
                        searches += 1;
                        if pw >= 0 { found += 1; }
                    }
                }
            }
        }
        for st in 40 {
            let s = text[st..];
            let want = plain_any(s, ma);
            if find_any(s, prepared[ka]) != want {
                wrong += 1;
                print("text any ", ka, " ", st);
            }
            let wa = wrong_alls(s, ma, prepared[ka]);
            if wa > 0 {
                wrong += wa;
                print("text all ", ka, " ", st);
            }
            alls += 5;
            searches += 1;
            if want >= 0 { found += 1; }
        }
    }
    print(searches, " searches, ", found, " found, ", alls, " find_all searches, ", wrong, " wrong");
}
