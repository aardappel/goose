// The trie of trie_nested.goose as a pool of nodes linked first child and next
// sibling.

import std;
import timing;
import trie_input;

struct Trie { next: Trie&<u32>?, first: Trie&<u32>?, ch: u8, end: bool }

recursive fn level(pool: Trie[>..]&, ws: Word[:], depth: i64) -> Trie? {
    var first: Trie? = null;
    var last:  Trie? = null;
    var i = 0;
    while i < ws.len {
        let ch = chars[ws[i].at + depth];
        let end = ws[i].len == depth + 1;
        var j = i + 1;
        while j < ws.len && chars[ws[j].at + depth] == ch { j++; }
        let n .= pool.push(Trie { next: null, first: null, ch: ch, end: end });
        n.first .= level(pool, ws[if end { i + 1 } else { i }..j], depth + 1);
        if last { last.next .= n; } else { first .= n; }
        last .= n;
        i = j;
    }
    return first;
}

fn has(top: Trie?, w: const u8[:]) -> bool {
    var n = top;
    var i = 0;
    while n {
        if n.ch != w[i] { n .= n.next; continue; }
        i++;
        if i == w.len { return n.end; }
        n .= n.first;
    }
    return false;
}

fn main() {
    generate();
    phase("build", REPS) { r =>
        var pool: Trie[>..] = [];
        let top = level(pool, words, 0);
        if top { 1 } else { 0 }
    };
    var pool: Trie[>..] = [];
    let top = level(pool, words, 0);
    phase("lookup", REPS) { r =>
        var c = r - r;
        for i in order {
            let w = text_of(words[i]);
            if has(top, w) { c++; }
            if has(top, w[1..]) { c++; }
        }
        c
    };
    print("bytes ", pool.to_bytes().len, " 0");
}
