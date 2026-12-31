// The words the trie_* programs index, sorted and distinct, and the order
// they are looked up in.

import std;
import rng;

let N = 150000;                           // words, before duplicates go
let REPS = 15;

struct Word { at: i32, len: i32 }

var chars: u8[>..]   = [];
var words: Word[>..] = [];
var order: i32[>..]  = [];

fn text_of(w: Word) -> const u8[:] { chars[w.at..w.at + w.len] }

fn less(a: const u8[:], b: const u8[:]) -> bool {
    let n = min(a.len, b.len);
    for i in n { if a[i] != b[i] { return a[i] < b[i]; } }
    return a.len < b.len;
}

fn generate() {
    var r:   u64       = 424242;
    var all: Word[>..] = [];
    for i in N {
        r = xs_next(r);
        let n = 3 + xs_mod(r, 8);
        all.push(Word { at: chars.len as! i32, len: n as! i32 });
        // Skewed, so that words share prefixes.
        for j in n { r = xs_next(r); chars.push(('a' + xs_mod(r, 5) * xs_mod(r >> 20, 6)) as! u8); }
    }
    sort(all[..]) { a, b => less(text_of(a), text_of(b)) };
    for w, i in all { if i == 0 || text_of(all[i - 1]) != text_of(w) { words.push(w); } }
    for i in words.len { r = xs_next(r); order.push(xs_mod(r, words.len) as! i32); }
}
