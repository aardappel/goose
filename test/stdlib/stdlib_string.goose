// runtime-debug: stdlib/string.goose emptiness, ASCII whitespace views,
// byte search, and non-overlapping replace, including empty patterns.
import std;
import string;

fn check(label: const u8[:], got: bool, want: bool) {
    if got != want { abort(str(label, ": got ", got, ", want ", want)); }
}

fn check_eq(label: const u8[:], got: const u8[:], want: const u8[:]) {
    if got != want {
        abort(str(label, ": got '", got, "', want '", want, "'"));
    }
}

fn test_empty_blank() {
    check("empty", string::is_empty(""), true);
    check("nonempty", string::is_empty("a"), false);
    check("spaces not empty", string::is_empty(" \t\n"), false);
    check("nul not empty", string::is_empty("\0"), false);

    check("blank empty", string::is_blank(""), true);
    check("blank spaces", string::is_blank(" \t\r\n\x0b\x0c"), true);
    check("blank one space", string::is_blank(" "), true);
    check("not blank letter", string::is_blank("a"), false);
    check("not blank lead", string::is_blank(" a"), false);
    check("not blank trail", string::is_blank("a "), false);
    check("not blank mid", string::is_blank("a b"), false);
    check("not blank nul", string::is_blank("\0"), false);
    check("not blank other ctl", string::is_blank("\x1f"), false);
    check("not blank del", string::is_blank("\x7f"), false);
    check("not blank nbsp byte", string::is_blank("\xa0"), false);

    let buf: u8[3] = [' ', 0, ' '];
    check("nul between spaces", string::is_blank(buf), false);
    check("buf not empty", string::is_empty(buf), false);
}

fn test_trim() {
    check_eq("trim empty", string::trim(""), "");
    check_eq("trim blank", string::trim(" \t\r\n\x0b\x0c"), "");
    check_eq("trim none", string::trim("hi"), "hi");
    check_eq("trim both", string::trim("  hi \n"), "hi");
    check_eq("trim lead", string::trim("\t\thi"), "hi");
    check_eq("trim trail", string::trim("hi  "), "hi");
    check_eq("trim mid", string::trim("  a b\tc  "), "a b\tc");
    check_eq("trim vt ff", string::trim("\x0bX\x0c"), "X");

    // A view of the middle: neighbours outside the slice stay out.
    let host = "X  hi  Y";
    check_eq("trim view", string::trim(host[1..7]), "hi");

    var buf: u8[>..] = [];
    buf.append("  hello  ");
    check_eq("trim buf", string::trim(buf), "hello");
    check_eq("trim leaves buf", buf, "  hello  ");

    // Same bytes as std's trim, which shares is_space.
    for s in ["", " ", "hi", "  hi \n", "\x0bX\x0c", " a b ", "\t"] {
        check_eq(str("agree trim ", s), string::trim(s), trim(s));
        check(str("agree blank ", s), string::is_blank(s), trim(s).len == 0);
    }
}

fn test_search() {
    check("sw empty empty", string::starts_with("", ""), true);
    check("sw empty pre", string::starts_with("", "a"), false);
    check("sw empty prefix", string::starts_with("hello", ""), true);
    check("sw yes", string::starts_with("hello", "he"), true);
    check("sw whole", string::starts_with("hello", "hello"), true);
    check("sw long", string::starts_with("hello", "hello!"), false);
    check("sw case", string::starts_with("hello", "He"), false);
    check("sw mid", string::starts_with("hello", "ell"), false);
    check("sw tail", string::starts_with("hello", "lo"), false);

    check("ew empty empty", string::ends_with("", ""), true);
    check("ew empty suf", string::ends_with("", "a"), false);
    check("ew empty suffix", string::ends_with("hello", ""), true);
    check("ew yes", string::ends_with("hello", "lo"), true);
    check("ew whole", string::ends_with("hello", "hello"), true);
    check("ew long", string::ends_with("hello", "!hello"), false);
    check("ew case", string::ends_with("hello", "LO"), false);
    check("ew head", string::ends_with("hello", "he"), false);
    check("ew almost", string::ends_with("abc", "abd"), false);

    check("ct empty empty", string::contains("", ""), true);
    check("ct empty needle", string::contains("hello", ""), true);
    check("ct empty hay", string::contains("", "a"), false);
    check("ct yes", string::contains("hello", "ell"), true);
    check("ct whole", string::contains("hello", "hello"), true);
    check("ct long", string::contains("hello", "hello!"), false);
    check("ct case", string::contains("hello", "Hello"), false);
    check("ct overlap", string::contains("aaa", "aa"), true);
    check("ct too many", string::contains("aaa", "aaaa"), false);
    check("ct repeat", string::contains("abcabc", "bca"), true);
    check("ct end", string::contains("zzzabczzz", "abc"), true);
    check("ct miss", string::contains("abc", "x"), false);
    check("ct first byte later", string::contains("ababc", "abc"), true);

    let host = "xxHelloY";
    let mid = host[2..7];
    check("sw view", string::starts_with(mid, "He"), true);
    check("ew view", string::ends_with(mid, "lo"), true);
    check("ew view neighbour", string::ends_with(mid, "oY"), false);
    check("ct view", string::contains(mid, "ell"), true);

    let raw: u8[5] = [0xff, 'a', 0, 'b', 0x80];
    let needle: u8[3] = ['a', 0, 'b'];
    check("ct nul", string::contains(raw, needle), true);
    check("sw high", string::starts_with(raw, raw[..1]), true);
    check("ew high", string::ends_with(raw, raw[4..]), true);

    check("sw agree", string::starts_with("hello", "he") == starts_with("hello", "he"), true);
    check("ew agree", string::ends_with("hello", "lo") == ends_with("hello", "lo"), true);
    check("ct agree", string::contains("ababc", "abc") == (find("ababc", "abc") >= 0), true);
}

fn agree_rep(s: const u8[:], from: const u8[:], to: const u8[:]) {
    var out: u8[>..] = [];
    format_replaced(out, s, from, to);
    check_eq(str("agree rep '", s, "' '", from, "' '", to, "'"), string::replace(s, from, to), out);
}

fn test_replace() {
    check_eq("rep basic", string::replace("the cat sat", "at", "og"), "the cog sog");
    check_eq("rep none", string::replace("abc", "x", "z"), "abc");
    check_eq("rep all", string::replace("aaa", "a", "bb"), "bbbbbb");
    check_eq("rep delete", string::replace("--a--b--", "--", ""), "ab");
    check_eq("rep longer", string::replace("a.b.a", ".", ".."), "a..b..a");
    check_eq("rep whole", string::replace("abc", "abc", "x"), "x");
    check_eq("rep whole delete", string::replace("abc", "abc", ""), "");
    check_eq("rep too long", string::replace("ab", "abc", "z"), "ab");
    check_eq("rep case", string::replace("Abc", "abc", "x"), "Abc");
    // Non-overlapping, left to right: the second "aa" shares the middle byte.
    check_eq("rep overlap", string::replace("aaa", "aa", "b"), "ba");
    check_eq("rep pairs", string::replace("aaaa", "aa", "b"), "bb");
    check_eq("rep adjacent", string::replace("abab", "ab", "x"), "xx");
    // The replacement is not searched again.
    check_eq("rep no rescan", string::replace("a", "a", "aa"), "aa");
    check_eq("rep no rescan mid", string::replace("x", "x", "xYx"), "xYx");
    // An empty pattern copies s. An empty haystack stays empty.
    check_eq("rep empty from", string::replace("abc", "", "x"), "abc");
    check_eq("rep both empty", string::replace("", "", "x"), "");
    check_eq("rep empty s", string::replace("", "a", "b"), "");
    check_eq("rep empty to keep", string::replace("a-b-c", "-", ""), "abc");

    var src: u8[>..] = [];
    src.append("a-b-a");
    check_eq("rep result", string::replace(src, "a", "xx"), "xx-b-xx");
    check_eq("rep leaves src", src, "a-b-a");

    let raw: u8[4] = ['a', 0, 'a', 0];
    let from: u8[1] = [0];
    let to: u8[2] = ['-', '-'];
    var want: u8[>..] = [];
    want.append("a--a--");
    check_eq("rep nul", string::replace(raw, from, to), want);

    agree_rep("the cat sat", "at", "og");
    agree_rep("aaa", "aa", "b");
    agree_rep("abc", "", "x");
    agree_rep("", "", "");
    agree_rep("a-b-a", "-", "");
    agree_rep("a", "a", "aa");
}

fn main() {
    test_empty_blank();
    test_trim();
    test_search();
    test_replace();
    print("ok");
}
