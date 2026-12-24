// runtime-debug: 32-byte byte-set masks match plain scans across set shapes,
// every SIMD lane, varied slice alignment, short tails, and longer inputs.
import std;

fn plain_mask(s: u8[:], members: bool[256]&) -> u64 {
    var mask: u64 = 0;
    let n = min(s.len, 32);
    for i in n {
        if members[s[i]] { mask |= (1 as u64) << i; }
    }
    return mask;
}

fn make_set(bytes: u8[:]) -> bool[256] {
    var members: bool[256] = [false; 256];
    for b in bytes { members[b] = true; }
    return members;
}

fn complement(members: bool[256]) -> bool[256] {
    var result = members;
    for &member in result { member = !member; }
    return result;
}

fn outside(members: bool[256]&) -> i64 {
    for b in 256 { if !members[b] { return b; } }
    return -1;
}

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

    var random: u64 = 12345;
    let separators: u8[6] = [' ', '\t', '\n', '\r', '\x0b', '\x0c'];
    var sample: u8[4096] = [0; 4096];
    for i in sample.len {
        random = (random * 1103515245 + 12345) % 2147483648;
        sample[i] = if i % 11 == 0 { separators[(random % 6) as i64] }
                    else { (random % 256) as u8 };
    }
    for start in 0..32 {
        for length in [0, 1, 7, 15, 16, 17, 31, 32, 33, 63, 64, 257, 1024, 4096 - start] {
            assert_words_match(sample[start..start + length]);
        }
    }
}

fn main() {
    var sets: (bool[256])[>..] = [];
    sets.push([false; 256]);
    sets.push([true; 256]);
    sets.push(make_set("a"));
    sets.push(make_set("ab"));
    sets.push(make_set("abz"));
    sets.push(complement(make_set(" ")));
    sets.push(complement(make_set(" \t\r\n\x0b\x0c")));
    sets.push(make_set([0x00, 0x7f, 0x80, 0xff]));
    var digits: bool[256] = [false; 256];
    for b in '0'..'9' + 1 { digits[b] = true; }
    sets.push(digits);
    var evens: bool[256] = [false; 256];
    for b in 128 { evens[2 * b] = true; }
    sets.push(evens);

    var source: u8[96] = [0; 96];
    for i in source.len { source[i] = ((i * 73 + 19) % 256) as u8; }

    for &members in sets {
        let prepared = byte_set(members);
        var fill = outside(members);
        if fill < 0 { fill = 0; }
        for start in [0, 1, 7, 15, 16, 31] {
            var lane_test: u8[64] = [fill as u8; 64];
            for pos in 32 {
                for value in 256 {
                    lane_test[start + pos] = value as u8;
                    let view = lane_test[start..start + 32];
                    assert(find_any_mask32(view, prepared) == plain_mask(view, members));
                }
                lane_test[start + pos] = fill as u8;
            }
        }
        for start in 32 {
            for n in [0, 1, 7, 15, 16, 17, 31, 32, 33, 40, 47, 63, 64] {
                let view = source[start..start + n];
                assert(find_any_mask32(view, prepared) == plain_mask(view, members));
            }
        }
    }

    var word_text: u8[100] = ['x'; 100];
    word_text[31] = ' ';
    word_text[32] = '\t';
    word_text[63] = '\n';
    word_text[64] = '\r';
    word_text[95] = '\x0b';
    word_text[96] = '\x0c';
    var word_count = 0;
    var word_bytes = 0;
    var word_lengths_squared = 0;
    each_word(word_text) { word =>
        word_count += 1;
        word_bytes += word.len;
        word_lengths_squared += word.len * word.len;
    };
    assert(word_count == 4 && word_bytes == 94 && word_lengths_squared == 2770);
    check_word_iterator();
    print("ok");
}
