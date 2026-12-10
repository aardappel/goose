// std's find on bytes (memchr and memcmp) gives what the generic find gives
// on any other element type: the first index, 0 for an empty needle, -1 for
// none, nothing before the start or past the end.
import std;

fn main() {
    let text = "the quick brown fox jumps over the lazy dog";
    print(find(text, "the"), " ", find(text[1..], "the"), " ", find(text, "dog"), " ",
          find(text, "dogs"), " ", find(text, ""), " ", find(text, "x"));   // 0 30 40 -1 0 18
    print(find("", ""), " ", find("", "a"), " ", find("a", "ab"), " ", find("aaab", "aab"));  // 0 -1 -1 1
    print(find(text[4..9], "quick"), " ", find(text[4..8], "quick"));        // 0 -1
    var b: u8[>..] = [];
    b.append("héllo বাংলা");
    print(find(b, "বাংলা"), " ", find(b[3..], "l"));                         // 7 0
    let n: i32[4] = [1, 2, 3, 2];
    let two_three: i32[2] = [2, 3];
    let three_three: i32[2] = [3, 3];
    print(find(n[..], two_three[..]), " ", find(n[..], three_three[..]));           // 1 -1

    // Against the plain loop, over every needle length and hay length that
    // crosses the 16-byte steps and the switch to the scanner past 64 bytes,
    // in a hay of few distinct bytes.
    var seed: u64 = 12345;
    var bad = 0;
    var checks = 0;
    var hay: u8[>..] = [];
    var hl = 0;
    while hl <= 300 {
        hay.clear();
        var i = 0;
        while i < hl { seed = seed * 6364136223846793005 + 1442695040888963407; let c = ((seed >> 60) % 3) as i64; hay.append("abc"[c..c + 1]); i++; }
        var nl = 1;
        while nl <= 12 {
            var st = 0;
            while st + nl <= hl + 1 {
                let needle = if st + nl <= hl { hay[st..st + nl] } else { "abcabcabcabc"[..nl] };
                var want = -1;
                var j = 0;
                while j + nl <= hl { if hay[j..j + nl] == needle { want = j; break; } j++; }
                if find(hay[..], needle) != want { bad++; }
                checks++;
                st += 3;
            }
            nl++;
        }
        hl += if hl < 40 { 1 } else { 7 };
    }
    print(bad, " mismatches in ", checks > 1000);                           // 0 mismatches in true
}
