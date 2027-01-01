// A trie over sorted words in one tape: a node holds the nodes of the words
// that go on from it (spec 3.4).

import std;
import timing;
import trie_input;

struct Trie { ch: u8, end: bool, kids: Trie[u8] }

// The nodes for the words in `ws`, which share their first `depth` bytes and
// are longer than that.
recursive fn level(ws: Word[:], depth: i64) -> Trie[>..] {
    var out: Trie[>..] = [];
    var i = 0;
    while i < ws.len {
        let ch = chars[ws[i].at + depth];
        let end = ws[i].len == depth + 1;
        var j = i + 1;
        while j < ws.len && chars[ws[j].at + depth] == ch { j++; }
        out.push(Trie { ch: ch, end: end, kids: level(ws[if end { i + 1 } else { i }..j], depth + 1) });
        i = j;
    }
    return out;
}

recursive fn has(level: Trie[u8]&, w: const u8[:]) -> bool {
    for n in level {
        if n.ch == w[0] {
            if w.len == 1 { return n.end; }
            return has(n.kids, w[1..]);
        }
    }
    return false;
}

fn main() {
    generate();
    phase("build", REPS) { r =>
        var top: Trie[>..] = [];
        top.push(Trie { ch: 0, end: false, kids: level(words, 0) });
        top.len
    };
    var top: Trie[>..] = [];
    top.push(Trie { ch: 0, end: false, kids: level(words, 0) });
    phase("lookup", REPS) { r =>
        var c = r - r;
        for t in top {
            for i in order {
                let w = text_of(words[i]);
                if has(t.kids, w) { c++; }
                if has(t.kids, w[1..]) { c++; }
            }
        }
        c
    };
    print("bytes ", top.to_bytes().len, " 0");
}
