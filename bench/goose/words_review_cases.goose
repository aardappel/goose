// Cases from the PR review: short lines and long inputs with distinct word lengths.
import os;
import rng;
import std;

fn make_text(byte_count: i64, min_word: i64, max_word: i64, seed: u64) -> u8[>..] {
    let separators: u8[6] = [' ', '\t', '\n', '\r', '\x0b', '\x0c'];
    var text: u8[>..] = [];
    var state = seed;
    while text.len < byte_count {
        state = xs_next(state);
        let wanted = min_word + xs_mod(state, max_word - min_word + 1);
        let word_length = min(wanted, byte_count - text.len);
        for i in word_length {
            state = xs_next(state);
            text.push(('a' + xs_mod(state, 26)) as! u8);
        }
        if text.len < byte_count {
            text.push(separators[xs_mod(state >> 16, 6)]);
        }
    }
    return text;
}

fn measure(label: u8[:], text: u8[:], repetitions: i64) {
    var checksum: i64 = 0;
    let started = clock();
    for _ in repetitions {
        each_word(text) { word => checksum += word.len + word[0]; };
    }
    print(label, " ", text.len, " ", checksum, " ", clock() - started);
}

fn main() {
    measure("short-10", make_text(10, 1, 4, 10), 1000000);
    measure("short-20", make_text(20, 1, 5, 20), 1000000);
    measure("short-60", make_text(60, 1, 10, 60), 1000000);
    measure("short-200", make_text(200, 1, 10, 200), 1000000);
    measure("long-fixed-4", make_text(100000, 4, 4, 4), 1000);
    measure("long-mixed-1-10", make_text(100000, 1, 10, 10), 1000);
    measure("long-mixed-20-60", make_text(100000, 20, 60, 60), 1000);
}
