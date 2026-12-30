// runtime-debug: each_word matches a scalar reference across all chunk edges.
import std;

struct WordStats { words: i64, bytes: i64, lengths_squared: i64, fingerprint: i64 }

fn reference_space(b: u8) -> bool {
    b == ' ' || b == '\t' || b == '\n' || b == '\r' || b == '\x0b' || b == '\x0c'
}

fn reference_word_stats(s: u8[:]) -> WordStats {
    var stats = WordStats { words: 0, bytes: 0, lengths_squared: 0, fingerprint: 0 };
    var i = 0;
    while i < s.len {
        while i < s.len && reference_space(s[i]) { i += 1; }
        let start = i;
        while i < s.len && !reference_space(s[i]) { i += 1; }
        if i > start {
            let length = i - start;
            stats.words += 1;
            stats.bytes += length;
            stats.lengths_squared += length * length;
            for j in length {
                stats.fingerprint += (stats.words + 3) * (j + 1) * (s[start + j] as! i64 + 1);
            }
        }
    }
    return stats;
}

fn optimized_word_stats(s: u8[:]) -> WordStats {
    var stats = WordStats { words: 0, bytes: 0, lengths_squared: 0, fingerprint: 0 };
    each_word(s) { word =>
        stats.words += 1;
        stats.bytes += word.len;
        stats.lengths_squared += word.len * word.len;
        for j in word.len {
            stats.fingerprint += (stats.words + 3) * (j + 1) * (word[j] as! i64 + 1);
        }
    };
    return stats;
}

fn assert_words_match(s: u8[:]) {
    let expected = reference_word_stats(s);
    let actual = optimized_word_stats(s);
    assert(actual.words == expected.words && actual.bytes == expected.bytes &&
           actual.lengths_squared == expected.lengths_squared &&
           actual.fingerprint == expected.fingerprint);
}

fn check_word_iterator() {
    assert_words_match("");
    assert_words_match(" \t\n\r\x0b\x0c");
    assert_words_match("word");
    assert_words_match("one  two\tthree\r\n\x0b\x0c");

    var all_bytes: u8[256] = [0; 256];
    for i in all_bytes.len { all_bytes[i] = i as u8; }
    assert_words_match(all_bytes);

    // Check every length through 256 from eight different slice offsets.
    var sample: u8[264] = [0; 264];
    var random: u64     = 12345;
    let separators: u8[6] = [' ', '\t', '\n', '\r', '\x0b', '\x0c'];
    for i in sample.len {
        random = (random * 1103515245 + 12345) % 2147483648;
        sample[i] = if i % 11 == 0 { separators[(random % 6) as i64] }
                    else { (random % 256) as u8 };
    }
    for start in 0..8 {
        for length in 257 { assert_words_match(sample[start..start + length]); }
    }

    // Put every ASCII delimiter at every position around an 8-byte boundary.
    for separator in separators {
        for position in 65 {
            var boundary: u8[72] = ['x'; 72];
            boundary[position] = separator;
            assert_words_match(boundary);
        }
    }

    // Match the review's random-text differential check with varied lengths,
    // offsets, byte values, and whitespace placement.
    var fuzz:        u8[520] = [0; 520];
    var fuzz_random: u64     = 8675309;
    for _ in 40000 {
        fuzz_random = (fuzz_random * 1103515245 + 12345) % 2147483648;
        let length = (fuzz_random % 513) as i64;
        fuzz_random = (fuzz_random * 1103515245 + 12345) % 2147483648;
        let offset = ((fuzz_random >> 12) % 8) as i64;
        for i in length {
            fuzz_random = (fuzz_random * 1103515245 + 12345) % 2147483648;
            let value = (fuzz_random >> 16) % 256;
            fuzz[offset + i] = if value < 18 { separators[(value % 6) as i64] }
                               else { value as! u8 };
        }
        assert_words_match(fuzz[offset..offset + length]);
    }

    var long_run: u8[4096] = ['x'; 4096];
    assert_words_match(long_run);
    print("ok");
}

fn main() { check_word_iterator(); }
