// Streaming whitespace word-count benchmark on a generated corpus larger
// than the LangArena input. The corpus is generated once, then counted three
// times so setup cost is a small part of each measured process.

import dictionary;
import os;
import rng;
import std;

let N = 2000000;
let MAXW = 20;
let PASSES = 3;

fn count_words(text: u8[:]) -> i64 {
    var counts = dictionary<u8[:], i32> {};
    each_word(text) { word => counts.update(word, 0) { it += 1; }; };
    var checksum = 0;
    counts.each() { word, count => checksum += count * (word.len + word[0]); };
    return checksum;
}

fn main() {
    let vocab = N / 10 + 16;
    var r:                u64             = 12345;
    var dictionary_words: u8[..MAXW][>..] = [];
    for i in vocab {
        var word: u8[..MAXW] = [];
        r = xs_next(r);
        let length = 3 + xs_mod(r, 12);
        for j in length {
            r = xs_next(r);
            word.push(('a' + xs_mod(r, 26)) as! u8);
        }
        dictionary_words.push(word);
    }

    let separators: u8[6] = [' ', '\t', '\n', '\r', '\x0b', '\x0c'];
    var text: u8[>..] = [];
    for i in N {
        r = xs_next(r);
        let a = xs_mod(r, vocab);
        let index = (a * a) / vocab;
        text.append(dictionary_words[index]);
        r = xs_next(r);
        text.push(separators[xs_mod(r, separators.len)]);
    }

    let started = clock();
    var checksum = 0;
    for pass in PASSES { checksum += count_words(text); }
    print(text.len, " ", checksum, " ", clock() - started);
}
