// runtime-debug: stdlib/regex.goose. A table of patterns and texts, each
// printed with every match's groups as the regex crate finds them (the
// table was checked against the crate, regex 1.13 with Unicode off):
// literals, escapes, classes, the Perl classes, `.` with and without (?s),
// groups of every kind, flags, alternation, every repetition greedy and
// lazy; leftmost-first preference; captures that take no part, nest,
// repeat, or need the backtracker; empty matches and the rule for iterating
// over them; case folding; the assertions `^ $ \A \z \b \B` with and
// without (?m), at the ends of the text, beside empty matches and in
// captures, and a sample of the patterns the differential test against the
// crate generated (regex::bytes, Unicode off). Then the skip loops over
// long texts against plain counts, the errors and the regex a malformed
// pattern gives, patterns too large to compile, and the rest of the API.
import std;
import regex;

// s with its line breaks and tabs made visible.
fn visible(out: u8[>..]&, s: u8[:]) {
    var a: u8[>..] = [];
    format_replaced(a, s, "\n", "\\n");
    format_replaced(out, a, "\t", "\\t");
}

// "pattern" on "text": each match as its groups' spans, start,end per group.
fn show(pattern: u8[:], text: u8[:]) {
    var line: u8[>..] = [];
    visible(line, pattern);
    line.append(" on ");
    visible(line, text);
    line.append(" =>");
    let re = regex::compile(pattern);
    var n = 0;
    regex::each_captures(re, text) { c =>
        line.push(' ');
        for v, k in c.slots { format(line, if k == 0 { "" } else if k % 2 == 0 { "|" } else { "," }, v); }
        n++;
    };
    if n == 0 { line.append(" none"); }
    let s, e = regex::find(re, text);
    if regex::count(re, text) != n || regex::matches(re, text) != (n > 0) || (n > 0) != (s >= 0) {
        line.append(" (count, matches or find disagree)");
    }
    print(line);
}

fn main() {
    // Literals, escapes and classes.
    show("abc", "xabcabcab");
    show("a\\.b\\\\c\\-", "a.b\\c- axb\\c-");
    show("\\x41\\x7a\\t\\n", "Az\t\n");
    show("[a-c]+", "xaby cc d");
    show("[^a-c\\n]+", "abxyz\nqcb");
    show("[]a]+", "x]a]b");
    show("[a-]+|[-b]+", "a-b-");
    show("[\\d.]+", "v1.25 and 3");
    show("\\d+", "a12b345");
    show("\\w+", "foo_bar1 baz!");
    show("\\s+", "a \t\nb");
    show("\\D\\W\\S", "a b!c");
    show(".+", "ab\ncd");
    show("(?s).+", "ab\ncd");
    show("(?s:.)b", "\nb");
    show("a.c", "abc a\nc");

    // Groups and flags.
    show("(a)(b)?(c)", "ac abc");
    show("(?:ab)+", "ababa");
    show("(?P<word>\\w+)@(?<host>\\w+)", "me@host you@there");
    show("((a)|(b))+", "abba");
    show("(?i)hello", "HeLLo hello HELLO");
    show("(?i:a)b", "Ab AB ab");
    show("(?i)a(?-i:b)c", "ABC AbC abc");
    show("(?i)[a-c]x", "Bx bX");
    show("a(?i)b|c", "aB C c");
    show("(?is)a.b", "A\nB");

    // Alternation and leftmost-first preference.
    show("a|ab", "ab");
    show("ab|a", "ab");
    show("foo|foobar", "foobar");
    show("(a|ab)(c|bcd)(d*)", "abcd");
    show("x*y|x*z", "xxz");
    show("|a", "aa");

    // Repetition, greedy and lazy.
    show("a*", "aaa");
    show("a+?", "aaa");
    show("a??b", "ab b");
    show("a{2}", "aaaaa");
    show("a{2,}", "a aa aaaa");
    show("a{1,3}", "aaaaa");
    show("a{1,3}?", "aaaaa");
    show("a{0}b", "ab");
    show("a**", "aaa");
    show("a{2}{3}", "aaaaaaa");
    show("<.+>", "<a><b>");
    show("<.+?>", "<a><b>");
    show("(a+)(a+)", "aaaa");
    show("(a+?)(a+)", "aaaa");
    show("(ab|a)*c", "abac");
    show("(a*)*b", "aab");
    show("(a|)+b", "aab");

    // Empty matches.
    show("", "abc");
    show("a*", "baaa");
    show("x*", "axxb");
    show("a*?", "aa");
    show("(a*)b?", "ab");

    // Captures the backtracker finds.
    show("(\\w+)\\s+(\\w+)?", "one two three");
    show("(a|bc)+(d)", "abcad");
    show("([a-c]*)c([a-c]*)", "abcbca");

    // Assertions.
    show("^abc", "abcabc");
    show("abc$", "abcabc");
    show("\\Aa*", "");
    show("\\z", "");
    show("^", "ab");
    show("$", "ab");
    show("\\Aab|b\\z", "abab");
    show("$", "abc\n");
    show("a$", "a\n");
    show("^$", "");
    show("^$", "\n");
    show("a*$", "baa");
    show("^a*", "aab");
    show("(?:^|a)+", "aab");
    show("(?m)$", "abc\n");
    show("(?m)^", "a\nb");
    show("(?m)^", "\na\n");
    show("(?m)^$", "\n\n");
    show("(?m)^\\w+$", "ab\ncd e\n\nfg");
    show("(?m:^a)|^b", "b\na\nb");
    show("(?m)^a(?-m:$)", "a\na");
    show("(?m)\\A\\w|\\w\\z", "ab\ncd");
    show("(?im)^A", "a\nA");
    show("(?m)$\\n^", "a\n\nb");
    show("\\b", "");
    show("\\b", " a ");
    show("\\b", "ab cd");
    show("\\B", "");
    show("\\B", "ab cd");
    show("\\B", " ");
    show("\\bfoo\\b", "foo foobar barfoo foo");
    show("\\b\\w", "a_b c-d\ne");
    show("\\w\\b", "a_b c-d\ne");
    show("\\B\\w+\\B", "abcd ef g");
    show("x*\\b", "ab c");
    show("\\b{2}a", "a a");
    show("(?:\\b|b)+", "b");
    show("(?:\\A|b)+", "b");
    show("(a|\\b)+b", "ab b");
    show("\\b(\\w+)\\s+(\\w+)?", "one two three");
    show("(\\b\\w)(\\w*)", "ab cd");
    show("(^a|b)(c$)?", "ac bc");
    show("(?m)^(\\w+):(\\d*)$", "a:1\nb:\nc:3x");
    show("(\\b)(a*)(\\B)", "aa a");
    // generated
    show("\\z?((?:)\\A?\\b{2})*\\b", " x. A A..");
    show("\\b+?", "b \nxx");
    show("^?", "bb.");
    show("^??$.|\\z| {1,}", "aAa_\nb\nA_a");
    show("\\W\\B\\A|(?m:[a ]\\b)", "ba ");
    show("\\A{1,}?(?:$\\A{1,2})_|\\B.", "bb xa.\naax");
    show("(?m)\\s\\A?.*", " \n\na_.  Aa");
    show("\\z+?(()(?i:){1,}|)", "xaxxbbA.a_A");
    show("\\B|\\B{1,}(?i:\\w?(?:)+)", ". A_ ");
    show("(?m)[a ].*?\\w?|\\A?|\\A", " \nb");
    show("(?m)\\nx|^|^$", "..bb\n_ab");
    show("\\B^", ". x_\n\nb");
    show(" *\\z()+?|\\b ^+", "aA.axx x\n\n.x");
    show("(?-m:\\z^a)?\\A?", " A\nxb \n\nbA");
    show("(?:)(|([ab])*)${1,}", "A..xx\n.");
    show("(?m)$|()(?s:.)b|(?s:.)", "A.b");

    // The skip loops: sparse matches in long texts, counted against a plain
    // count of the words written there.
    var text: u8[>..] = [];
    var r = rng { 3 };
    var words = 0;
    var mails = 0;
    for i in 3000 {
        let k = r.rand_int(100);
        if k == 0 { text.append("xyz123 "); words++; }
        else if k == 1 { text.append("ab@cd.com "); mails++; }
        else if k == 2 { text.append("@@.com "); }
        else { text.append(if k % 2 == 0 { "plain " } else { "words " }); }
    }
    let prefix = regex::compile("xyz\\d+");
    let mail = regex::compile("\\w+@\\w+\\.com");
    let rare = regex::compile("Q");
    print(regex::count(prefix, text) == words, " ", regex::count(mail, text) == mails, " ",
          regex::count(rare, text), " ", prefix.skip == regex::Skip.Prefix, " ",
          mail.skip == regex::Skip.Inner);

    // The skip loops with assertions, over lines: the prefix test, the
    // line skip, and patterns anchored at the ends of the text.
    var lines: u8[>..] = [];
    var keys = 0;
    var tokens = 0;
    for i in 3000 {
        let k = r.rand_int(50);
        if k == 0 { lines.append("key: v\n"); keys++; }
        else if k == 1 { lines.append("  xyz12 b\n"); tokens++; }
        else if k == 2 { lines.append("  axyz12 xyz3b\n"); }
        else { lines.append(if k % 2 == 0 { "  plain words\n" } else { "  words\n" }); }
    }
    let token = regex::compile("\\bxyz\\d+\\b");
    let key = regex::compile("(?m)^\\w+:");
    let first = regex::compile("\\A  ");
    let start = regex::compile("^key");
    let last = regex::compile("\\w\\n\\z");
    let ends = regex::compile("(?m)\\w$");
    print(regex::count(token, lines) == tokens, " ", regex::count(key, lines) == keys, " ",
          token.skip == regex::Skip.Prefix, " ", key.skip == regex::Skip.Line, " ",
          regex::count(first, lines), " ", regex::count(start, lines), " ", regex::count(last, lines), " ",
          regex::count(ends, lines) == 3000);
    // Anchored at the start of the text: one attempt there, nothing to skip to.
    print(regex::compile("^GET /").skip == regex::Skip.Scan, " ", regex::compile("\\Aab|\\Acd").skip == regex::Skip.Scan);

    // Errors, and the regex a malformed pattern gives.
    let bad = ["[", "[a", "(", "(a", "a)", "*a", "+", "a{", "a{1", "a{x}", "a{2,1}", "a{1001}",
               "\\", "\\q", "\\xg1", "[z-a]", "(?x)", "(?P<n", "[[a]]", "[a--b]", "[\\w&&x]", "\\b{start}", "\\<", "\\>", "(?R)",
               "(?:a{1000}){20}", "[ab]*a[ab]{20}"];
    for p in bad {
        var err: u8[>..] = [];
        let re = regex::compile(p, err);
        let s, e = regex::find(re, "aaa[ab]");
        print(err, " / ", regex::matches(re, "a"), " ", regex::count(re, "aaa"), " ", s, " ", e);
    }

    // The rest of the API.
    let re = regex::compile("""\{\{\s*(\w+)\s*\}\}""");
    var out: u8[>..] = [];
    out.append("> ");
    regex::format_replaced(out, re, "Hi {{ name }}, {{x}}{{y}} {{ z") { caps =>
        let g = regex::group(caps, 1);
        let with: u8[>..] = if g == "name" { "you" } else { str("<", g, ">") };
        with
    };
    print(out);
    let s, e = regex::find(re, "no match");
    print(s, " ", e, " ", regex::matches(re, "{{a}}"), " ", regex::matches(re, "{{}}"));
    let opt = regex::compile("(a)|(b)");
    regex::each_captures(opt, "ab") { c =>
        print(regex::group(c, 0), " [", regex::group(c, 1), "] [", regex::group(c, 2), "] ",
              c.slots[2], " ", c.slots[4]);
    };

    // A block's `return` leaves the function calling the search.
    fn second_digit_run(t: u8[:]) -> i64 {
        let digits = regex::compile("\\d+");
        var n = 0;
        regex::each_match(digits, t) { s, e =>
            if n == 1 { return s; }
            n++;
        };
        return -1;
    }
    print(second_digit_run("a1b22c333"), " ", second_digit_run("a1"));

    // each_split: normal, empty input, leading/trailing/adjacent, nullable,
    // assertions, malformed regex, slices outliving the block, early return.
    fn show_split(pattern: u8[:], text: u8[:]) {
        var line: u8[>..] = [];
        line.append("split ");
        visible(line, pattern);
        line.append(" on ");
        visible(line, text);
        line.append(" =>");
        let re = regex::compile(pattern);
        regex::each_split(re, text) { part =>
            line.append(" [");
            visible(line, part);
            line.push(']');
        };
        print(line);
    }
    show_split("[,\\s]+", "a, b  c");
    show_split(",", "abc");
    show_split(",", "");
    show_split("", "");
    show_split("a*", "");
    show_split("", "abc");
    show_split(",", ",a,,b,");
    show_split("a*", "baaa");
    show_split("x*", "axxb");
    show_split("^", "ab");
    show_split("$", "ab");
    show_split("(?m)^", "a\nb");
    show_split("(?m)$", "a\nb");
    show_split("(?m)$\\n^", "a\n\nb");
    show_split("\\b", "ab cd");
    show_split("\\b", "");

    // Malformed regex matches nothing, so each_split yields the whole text
    // and template format_replaced copies it unchanged.
    var bad_err: u8[>..] = [];
    let bad_re = regex::compile("[", bad_err);
    var bad_split: u8[>..] = [];
    regex::each_split(bad_re, "a,b") { format(bad_split, "[", it, "]"); };
    var bad_rep: u8[>..] = [];
    regex::format_replaced(bad_rep, bad_re, "a,b", "$0!");
    print(bad_split, " / ", bad_rep);

    // Slices from each_split are rooted in the caller's text and outlive the block.
    var mutable_src: u8[>..] = [];
    mutable_src.append("one--two--three");
    var kept: const u8[:][>..] = [];
    let dashes = regex::compile("-+");
    regex::each_split(dashes, mutable_src) { kept.push(it); };
    print(kept.len, " ", kept[0], "|", kept[1], "|", kept[2]);

    // Early `return` from each_split, both mid-iteration and on the trailing part.
    fn split_at(pattern: u8[:], text: u8[:], target: i64) -> i64 {
        let re = regex::compile(pattern);
        var idx = 0;
        regex::each_split(re, text) { part =>
            if idx == target { return part.len; }
            idx++;
        };
        return -1;
    }
    print(split_at(",", "a,bb,ccc", 0), " ", split_at(",", "a,bb,ccc", 1), " ",
          split_at(",", "a,bb,ccc", 2), " ", split_at(",", "a,bb,ccc", 3), " ",
          split_at(",", "solo", 0));

    // Template format_replaced and format_expand.
    fn show_replace(pattern: u8[:], text: u8[:], with: u8[:]) {
        var out: u8[>..] = [];
        out.append("rep ");
        visible(out, pattern);
        out.append(" => ");
        let re = regex::compile(pattern);
        var res: u8[>..] = [];
        regex::format_replaced(res, re, text, with);
        visible(out, res);
        print(out);
    }
    // Literal fast path (no `$`).
    show_replace("\\d+", "a1b22c333", "#");
    show_replace("\\s+", "a  b\tc", "");
    show_replace("(a|bc)+(d)", "abcad x", "Z");
    show_replace("\\d+", "abc", "#");
    show_replace("\\d+", "", "#");
    show_replace("", "", "!");
    show_replace("", "ab", "-");
    show_replace("\\b", "ab cd", "|");

    // Appends to existing content in `out`.
    var prefixed: u8[>..] = [];
    prefixed.append("pre:");
    let word_re = regex::compile("(\\w+)");
    regex::format_replaced(prefixed, word_re, "hi", "[$1]");
    print(prefixed);

    // Capture expansion: $0/$1/${1}/$$, disambiguation, leading zeros,
    // optional/unmatched, out-of-range, non-numeric, overflow, lone $,
    // malformed braces, multi-digit groups, backtracker, assertions, nullable.
    show_replace("(\\w+)=(\\d+)", "x=1 y=2", "$2:$1[$0]");
    show_replace("(\\w+)", "hi", "[$1a][${1}a][$1_][${1}_][$1-]");
    show_replace("(\\w+)", "hi", "$$|$$1|$$$1|$$$$");
    show_replace("(a)(b)", "ab", "$00-$01-${02}");
    show_replace("(a)(b)?(c)", "ac abc", "($1|$2|$3)");
    show_replace("(a)", "a", "[$1][$2][${99}]");
    show_replace("(?P<word>\\w+)", "hi", "[$word][${word}][${}][${1a}][${1 2}][$1]");
    show_replace("(a)", "a", "[$99999999999999999999999999][${99999999999999999999999999}][${0000000000000000000000000001}]");
    show_replace("(a)", "a", "$! $ $- $");
    show_replace("(a)", "a", "${1");
    show_replace("(a)", "a", "${");
    show_replace("(a)", "a", "${1 $1");
    show_replace("(a)", "a", "${1${1}}");
    show_replace("(a)", "a", "${1} ${2");

    // Multiple replacement templates where an invalid or unclosed `${...`
    // construct is followed by another valid replacement reference.
    let pair_re = regex::compile("(\\w+)=(\\d+)");
    fn show_pair_tpl(re: regex::Regex&, tpl: u8[:]) {
        var out: u8[>..] = [];
        out.append("tpl ");
        visible(out, tpl);
        out.append(" => ");
        var res: u8[>..] = [];
        regex::format_replaced(res, re, "x=1 y=2", tpl);
        visible(out, res);
        print(out);
    }
    show_pair_tpl(pair_re, "${bad}$1");
    show_pair_tpl(pair_re, "${bad}${2}");
    show_pair_tpl(pair_re, "${1a}->$2/${1}");
    show_pair_tpl(pair_re, "${}$2");
    show_pair_tpl(pair_re, "${1 $2");
    show_pair_tpl(pair_re, "${bad $1 $$ $0");
    show_pair_tpl(pair_re, "${1 ${2 $2");
    show_pair_tpl(pair_re, "${1 ${2}${1}");
    show_pair_tpl(pair_re, "${1 ${2} $2");

    show_replace("(a)(b)(c)(d)(e)(f)(g)(h)(i)(j)", "abcdefghij", "$10-${10}-$11");
    show_replace("([a-c]*)c([a-c]*)", "abcbca", "$2/$1");
    show_replace("(?m)^(\\w+):(\\d*)$", "a:1\nb:\nc:3x", "$1=[$2]");
    show_replace("a*", "baaa", "[$0]");

    // Direct format_expand: normal captures, empty/odd slots, and many unclosed `${`.
    var exp_out: u8[>..] = [];
    exp_out.append("exp:");
    let kv_re = regex::compile("(\\w+)-(\\d+)");
    regex::each_captures(kv_re, "k-7") { caps =>
        regex::format_expand(exp_out, caps, "${2}/${1}/$$");
    };
    let empty_slots: i64[] = [];
    let empty_caps = regex::Captures { text: "abc", slots: empty_slots };
    exp_out.push(' ');
    regex::format_expand(exp_out, empty_caps, "$0-${0}-$$-$");
    let odd_slots: i64[] = [0];
    let odd_caps = regex::Captures { text: "abc", slots: odd_slots };
    exp_out.push(' ');
    regex::format_expand(exp_out, odd_caps, "$0-${0}-ok");
    print(exp_out);

    var many_open: u8[>..] = [];
    for i in 2000 { many_open.append("${"); }
    var many_out: u8[>..] = [];
    regex::format_expand(many_out, empty_caps, many_open);
    print(many_out.len == many_open.len && many_out == many_open);
}
